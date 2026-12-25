// OG-216 (cluster K29): RetailWorldScriptManagerHost, the production RetailScriptManagerHost
// (world_host_script_manager.h), against original execution (tests/world_host_script_manager_original.inc,
// port/build/reviews/OG-216/og216_oracle.py).
//
// The oracle runs the original ScriptManager::update 0x33f511 / pause 0x33d105 / playerDrives 0x33d141 with
// the real AnimObject and ASprite::GetAnimDuration over the retail intro / cinematics_hud / huds sprites and
// writes, per section, the K29 host calls in order ("~ ..." rows are the original callees inside a K29
// method, "vm ..." rows the Script VM calls) and the ScriptManager state after each driver step ("> ...").
// Here the same steps run the ported RetailScriptManager (retail_mission.h) over the production host, whose
// owners are native: the setup sprites read from the retail data, the application RetailMenuManager /
// TouchScreenBase / RetailEventManager / bIsInCutscene, a K11 RetailWorldHud over a RetailHud of
// huds.bsprite, a K13 RetailAchievementState of the retail catalogue and a RetailMission. The test doubles
// are the session rows (ScriptManager +0x10 / +0x3c, the Player words), the K30 RetailMissionHost and the
// K31 owner of the ScriptManager +0x40 slot and of the s_failure block (RetailScriptManagerMissionFlow). A section stops at a host method whose
// callee has no native owner: the method must throw, naming that callee, before any effect, and the rows up to
// it must match.
//
//   world_host_script_manager_test --assets <retail data>
#include "world_host_script_manager.h"

#include "IFileStream.h"
#include "TouchScreenBase.h"
#include "../core/Rect.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_actor_scene.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_gs3d_orientation.h"
#include "retail_loading_screen.h"
#include "retail_menu.h"
#include "retail_save.h"
#include "retail_script_vm.h"
#include "retail_sprite.h"
#include "retail_sprite_globals.h"
#include "retail_vehicle.h"
#include "session_test_support.h"
#include "win32_touch.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_mission.h"
#include "world_host_mission_flow.h"
#include "world_host_player.h"
#include "world_host_player_parts.h"
#include "world_host_script_flow.h"
#include "world_host_wanted.h"
#include "world_session.h"
#include "world_session_strict_hosts.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
struct OracleRow {
    const char *section, *line;
};
const OracleRow oracle[] = {
#include "world_host_script_manager_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
bool startsWith(const std::string &text, const char *prefix) { return text.rfind(prefix, 0) == 0; }
std::vector<std::string> oracleRows(const std::string &section) {
    std::vector<std::string> rows;
    for (const auto &row : oracle)
        if (section == row.section)
            rows.push_back(row.line);
    require(!rows.empty(), "no oracle rows for " + section);
    return rows;
}
template <class F> std::string thrown(F &&f) {
    try {
        f();
    } catch (const std::logic_error &e) {
        return e.what();
    }
    return {};
}

// ---------------------------------------------------------------- dependencies (test doubles)
// The session rows: ScriptManager +0x10 / +0x3c, the K13 state and the PlayerTest words.
struct Session final : RetailWorldScriptManagerSession {
    std::int32_t state = 0;
    RetailMission *missionObject = nullptr;
    RetailAchievementState &achievementState;
    std::uint32_t flags = 0;
    bool byte424 = false, flag383 = false;
    std::optional<std::int32_t> vehicle;
    explicit Session(RetailAchievementState &s) : achievementState(s) {}
    std::int32_t cinematicState() override { return state; }
    RetailMission *mission() override { return missionObject; }
    RetailAchievementState &achievements() override { return achievementState; }
    std::uint32_t playerFlags240() override { return flags; }
    bool playerByte424() override { return byte424; }
    bool playerFlag383() override { return flag383; }
    void setPlayerFlag383() override { flag383 = true, row("setPlayerFlag383"); }
    std::optional<std::int32_t> playerVehicleIndex() override { return vehicle; }
    // OG-327: the ScriptManager::setState rows, recorded in call order (setState's own test below).
    std::vector<std::string> setStateRows;
    bool skipped = false, lastUsedVehicle = false;
    void row(const std::string &text) { setStateRows.push_back(text); }
    void setCinematicState(std::int32_t s) override { state = s, row(fmt("setCinematicState %d", s)); }
    bool cutsceneSkipped() override { return row("cutsceneSkipped"), skipped; }
    void clearCutsceneSkipped() override { skipped = false, row("clearCutsceneSkipped"); }
    void resumeBlockingCommands() override { row("resumeBlockingCommands"); }
    void setCutsceneSkipped() override { skipped = true, row("setCutsceneSkipped"); }
    void skipBlockingCommands() override { row("skipBlockingCommands"); }
    void setCameraTouchScreenInputs(bool v) override { row(fmt("setCameraTouchScreenInputs %d", v ? 1 : 0)); }
    void cameraUpdateUpVector(float a) override { row(fmt("cameraUpdateUpVector %g", static_cast<double>(a))); }
    void lockControls() override { row("lockControls"); }
    void unlockControls() override { row("unlockControls"); }
    void storeWantedLevel() override { row("storeWantedLevel"); }
    void resetWantedLevel() override { row("resetWantedLevel"); }
    void lockWantedLevel(std::int32_t l) override { row(fmt("lockWantedLevel %d", l)); }
    void unlockWantedLevel() override { row("unlockWantedLevel"); }
    void restoreWantedLevel() override { row("restoreWantedLevel"); }
    void playerClearTarget() override { row("playerClearTarget"); }
    void playerGoToIdle() override { row("playerGoToIdle"); }
    void playerSetNextAnimation(std::int32_t id) override { row(fmt("playerSetNextAnimation %d", id)); }
    void clearPlayerUnknown377() override { row("clearPlayerUnknown377"); }
    bool playerHasLastUsedVehicle() override { return row("playerHasLastUsedVehicle"), lastUsedVehicle; }
    void relocateLastUsedVehicle() override { row("relocateLastUsedVehicle"); }
    void forceDespawn(std::int32_t type) override { row(fmt("forceDespawn %d", type)); }
};
// K42: the MenuFX of MenuManager::setText / getDepth. Every text field exists and starts hidden.
struct MenuHost final : RetailMenuHost {
    std::array<char, retailMenuTextSlots> fields{};
    std::int32_t menuDepth = 1;
    std::vector<std::string> texts;
    [[noreturn]] static void unused(const char *what) { throw std::runtime_error(std::string("RetailMenuHost::") + what); }
    std::int32_t depth() override { return menuDepth; }
    double timeStamp() override { unused("timeStamp"); }
    std::vector<std::int32_t> touches() override { unused("touches"); }
    RetailMenuTouch touch(std::int32_t) override { unused("touch"); }
    bool touchInZone(const RetailMenuZone &) override { unused("touchInZone"); }
    void clearTouches() override { unused("clearTouches"); }
    void updateCursor(const RetailFxCursor &, std::int32_t) override { unused("updateCursor"); }
    void updateMenuFX(std::int32_t) override { unused("updateMenuFX"); }
    std::int32_t widgetCount() override { unused("widgetCount"); }
    bool widgetPresent(std::int32_t) override { unused("widgetPresent"); }
    bool widgetVisible(std::int32_t) override { unused("widgetVisible"); }
    bool widgetCharacterVisible(std::int32_t) override { unused("widgetCharacterVisible"); }
    std::int32_t widgetCharacterPlayState(std::int32_t) override { unused("widgetCharacterPlayState"); }
    void hideWidgetCharacter(std::int32_t) override { unused("hideWidgetCharacter"); }
    bool tutorialCursorPressed(std::int32_t) override { unused("tutorialCursorPressed"); }
    std::int32_t optionSettingsDepth() override { unused("optionSettingsDepth"); }
    void refreshOptionSettings() override { unused("refreshOptionSettings"); }
    void playSound(std::int32_t) override { unused("playSound"); }
    std::vector<std::string> pushed; // MenuManager::push 0x2e64bd (the silent push plays no sound)
    void pushState(const char *name) override { pushed.push_back(name), ++menuDepth; }
    void switchState(const char *) override { unused("switchState"); }
    void popState() override { unused("popState"); }
    std::string currentStateName() override { unused("currentStateName"); }
    void refreshCurrentState() override {}
    RetailFxRef findText(const char *path) override {
        for (std::size_t i = 0; i < retailMenuTextFields.size(); ++i)
            if (std::string(path) == retailMenuTextFields[i])
                return reinterpret_cast<RetailFxRef>(&fields[i]);
        unused("findText of an unknown path");
    }
    bool textVisible(RetailFxRef) override { return false; }
    void setTextVisible(RetailFxRef, bool) override {}
    void setMenuText(RetailFxRef, const char *text, bool) override { texts.push_back(text); }
    std::optional<std::int32_t> textHeight(RetailFxRef) override { unused("textHeight"); }
    std::optional<std::int32_t> textY(RetailFxRef) override { unused("textY"); }
    void setTextY(RetailFxRef, double) override { unused("setTextY"); }
    std::int32_t screenHeight() override { unused("screenHeight"); }
    const char *string(std::int32_t id) override {
        static std::string text;
        text = fmt("string %d", id);
        return text.c_str();
    }
};
// Application +0x2c: getTouchIDInitiatedInRegion answers the configured touch id and records the region.
struct Touch final : TouchScreenBase {
    long id = -1;
    std::vector<std::array<float, 4>> regions;
    short getLeftBound() const override { return 0; }
    short getRightBound() const override { return 479; }
    short getTopBound() const override { return 0; }
    short getBottomBound() const override { return 319; }
    long getTouchIDInitiatedInRegion(const irr::core::rect<float> &r) const override {
        const_cast<Touch *>(this)->regions.push_back(
            {r.UpperLeftCorner.X, r.UpperLeftCorner.Y, r.LowerRightCorner.X, r.LowerRightCorner.Y});
        return id;
    }
};
struct HudPlayer final : RetailWorldHudPlayer {
    bool walking = false; // OG-327: setState's CHudManager::show reads the Player's vehicle (none: walking)
    std::optional<std::int32_t> vehicleMetatype() override {
        if (!walking)
            throw std::runtime_error("no HUD transition");
        return std::nullopt;
    }
};
struct HudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { throw std::runtime_error("no HUD transition"); }
    void enableAccelerometer() override { throw std::runtime_error("no HUD transition"); }
    void disableAccelerometer() override { throw std::runtime_error("no HUD transition"); }
};
// K30: checkScreenPress is its screenPressed; Mission::update in states 0 / 2 / 4 reads the intro
// animation and the skip words. Nothing else is reached.
struct MissionHost final : RetailMissionHost {
    std::int32_t screenPresses = 0;
    [[noreturn]] static void unused(const char *what) {
        throw std::runtime_error(std::string("RetailMissionHost::") + what + " is not reached");
    }
    void clearInCutscene() override { unused("clearInCutscene"); }
    void sampleAndSave() override { unused("sampleAndSave"); }
    void setText(std::int32_t, std::int32_t) override { unused("setText"); }
    void setTouchScreenInputs(bool) override { unused("setTouchScreenInputs"); }
    void loadIntroSprite(const std::string &) override { unused("loadIntroSprite"); }
    void setIntroAnimation(std::int32_t) override { unused("setIntroAnimation"); }
    void restartIntroAnimation() override { unused("restartIntroAnimation"); }
    std::int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { unused("introAnimationOver"); }
    void updateIntroAnimation(std::int32_t) override { unused("updateIntroAnimation"); }
    void drawIntroAnimation() override { unused("drawIntroAnimation"); }
    void soundStop(std::int32_t) override { unused("soundStop"); }
    void playPriorityAudio(std::int32_t) override { unused("playPriorityAudio"); }
    void playSound(std::int32_t, bool) override { unused("playSound"); }
    bool hudVisible() override { unused("hudVisible"); }
    void hideHud() override { unused("hideHud"); }
    void showHud() override { unused("showHud"); }
    void resetWantedLevel() override { unused("resetWantedLevel"); }
    bool screenPressed() override { return ++screenPresses, false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { unused("inCinematic"); }
    void unloadAllSounds() override { unused("unloadAllSounds"); }
    void clearPhotoTargets() override { unused("clearPhotoTargets"); }
    void addCash(std::int32_t, std::int32_t) override { unused("addCash"); }
    void recordMissionCash(std::int32_t) override { unused("recordMissionCash"); }
    void recordMissionEnded() override { unused("recordMissionEnded"); }
    std::int32_t ambientSound() override { unused("ambientSound"); }
    bool evaluateCondition(std::int32_t, std::int32_t) override { unused("evaluateCondition"); }
    std::int32_t conditionCause(std::int32_t) override { unused("conditionCause"); }
    void drawCondition(std::int32_t) override { unused("drawCondition"); }
    void deleteCondition(std::int32_t) override { unused("deleteCondition"); }
    std::array<std::int32_t, 2> screenDimensions() override { unused("screenDimensions"); }
    void drawRectangle(std::uint8_t, std::int32_t, std::int32_t) override { unused("drawRectangle"); }
};
// K31: the ScriptManager +0x40 Revive slot and s_failure block owner (RetailWorldMissionManagerHost in
// production), recorded. The oracle sections run with an empty slot (updateRevive false); the Revive and the
// s_failure block (its callees are the oracle's "~ " endpoint rows) are tested in K31
// (tests/world_host_mission_flow.cpp).
struct ReviveSlot final : RetailScriptManagerMissionFlow {
    std::vector<std::int32_t> calls;
    bool result = false;
    int failures = 0;
    // The oracle replays stop at the block: its effects (Mission::idle, the pushed GSFailure, the script
    // rewind of the next update) belong to the K31 owner, which this K29 rig does not compose.
    bool replayStop = true;
    bool updateRevive(std::int32_t elapsed) override { return calls.push_back(elapsed), result; }
    void enterFailure() override {
        ++failures;
        if (replayStop)
            throw std::logic_error("test rig: the s_failure block runs in its K31 owner (tests/world_host_mission_flow.cpp), "
                                   "not composed by this K29 replay");
    }
};

// The K29 calls in oracle vocabulary, forwarded to the production host. The method is logged before it
// runs, so a method that throws is the last row.
struct Logged final : RetailScriptManagerHost {
    RetailWorldScriptManagerHost &h;
    Session &session;
    std::vector<std::string> &log;
    Logged(RetailWorldScriptManagerHost &host, Session &s, std::vector<std::string> &calls)
        : h(host), session(s), log(calls) {}
    std::int32_t vehicleNameAnimation() override { return h.vehicleNameAnimation(); }
    bool vehicleNameAnimationOver() override { return h.vehicleNameAnimationOver(); }
    void updateVehicleNameAnimation(std::int32_t e) override {
        log.push_back(fmt("updateVehicleNameAnimation %d", e)), h.updateVehicleNameAnimation(e);
    }
    void setVehicleNameAnimation(std::int32_t a) override {
        log.push_back(fmt("setVehicleNameAnimation %d", a)), h.setVehicleNameAnimation(a);
    }
    void setText(std::int32_t s, std::int32_t id) override { log.push_back(fmt("setText %d %d", s, id)), h.setText(s, id); }
    std::int32_t textId(std::int32_t s) override { return h.textId(s); }
    std::optional<std::int32_t> playerVehicleNameText() override { return h.playerVehicleNameText(); }
    std::int32_t cinematicState() override { return h.cinematicState(); }
    void setInCutscene() override { log.push_back("setInCutscene"), h.setInCutscene(); }
    void updateSkipButton() override { log.push_back("updateSkipButton"), h.updateSkipButton(); }
    bool skipButtonTouched() override { return h.skipButtonTouched(); }
    void checkScreenPress() override { log.push_back("checkScreenPress"), h.checkScreenPress(); }
    void setBarsAnimation(std::int32_t a) override { log.push_back(fmt("setBarsAnimation %d", a)), h.setBarsAnimation(a); }
    std::int32_t barsAnimation() override { return h.barsAnimation(); }
    bool barsAnimationOver() override { return h.barsAnimationOver(); }
    void updateBars(std::int32_t e) override { log.push_back(fmt("updateBars %d", e)), h.updateBars(e); }
    // og216_oracle.py ends ScriptManager::setState 0x33f1ed as an endpoint that stores +0x10 (set_state): the
    // replay does the same (the session row the production setState ends with); setState's own body is tested
    // against its disassembly below (OG-327).
    void setManagerState(std::int32_t s) override {
        log.push_back(fmt("setManagerState %d", s));
        if (s != h.cinematicState())
            session.setCinematicState(s);
    }
    std::uint32_t playerFlags() override { return h.playerFlags(); }
    bool playerUnknown424() override { return h.playerUnknown424(); }
    std::int32_t missionState() override { return h.missionState(); }
    void enterFailure() override { log.push_back("enterFailure"), h.enterFailure(); }
    void missionUpdate(std::int32_t e) override { log.push_back(fmt("missionUpdate %d", e)), h.missionUpdate(e); }
    bool hasNewCompletedAchievements() override { return h.hasNewCompletedAchievements(); }
    void showNextAchievement() override { log.push_back("showNextAchievement"), h.showNextAchievement(); }
    void hideAchievement() override { log.push_back("hideAchievement"), h.hideAchievement(); }
    bool tutorialsEnabled() override { return h.tutorialsEnabled(); }
    std::int32_t menuDepth() override { return h.menuDepth(); }
    bool hudMessageDisplayed() override { return h.hudMessageDisplayed(); }
    bool playerFlag383() override { return h.playerFlag383(); }
    bool hudWeaponVisible() override { return h.hudWeaponVisible(); }
    void showWeaponTutorial() override { log.push_back("showWeaponTutorial"), h.showWeaponTutorial(); }
    std::int32_t introAnimation() override { return h.introAnimation(); }
    bool introAnimationOver() override { return h.introAnimationOver(); }
    void updateIntroAnimation(std::int32_t e) override {
        log.push_back(fmt("updateIntroAnimation %d", e)), h.updateIntroAnimation(e);
    }
    bool updateRevive(std::int32_t e) override { return h.updateRevive(e); }
};

RetailSprite readSprite(ResourceFileSystem &files, const char *name) {
    const std::unique_ptr<IFileStream> file(files.openResource(name));
    require(file != nullptr, name);
    return readRetailSprite(*file);
}

// og216_oracle.py World(...) arguments.
struct Config {
    std::int32_t state = 0, mission = 0;
    std::uint32_t flags = 0;
    bool byte424 = false, flag383 = false, tutorials = true;
    std::int32_t depth = 1;
    bool message = false, weapon = false, achievement = false;
    std::int32_t text = -1;
    std::optional<std::int32_t> vehicle;
    long touch = -1;
};

struct Application {
    RetailSprite &hudSprite;
    RetailAchievementState achievements;
    MenuHost menuHost;
    RetailMenuManager menu{menuHost};
    Touch touch;
    RetailEventManager events;
    bool inCutscene = false;
    RetailHud hud{hudSprite};
    HudPlayer hudPlayer;
    HudControls hudControls;
    RetailWorldHud worldHud{hud, inCutscene, hudPlayer, hudControls};
    RetailMissionTextState text;
    RetailMission mission{text};
    Session session{achievements};
    MissionHost missionHost;
    ReviveSlot reviveSlot;
    RetailWorldScriptManagerHost host;
    RetailScriptVm vm{{}};
    RetailScriptManager manager;
    std::vector<std::string> calls;
    Logged logged{host, session, calls};

    Application(ResourceFileSystem &files, RetailSprite &huds, RetailScriptManagerSprites sprites, const Config &c)
        : hudSprite(huds), achievements(readRetailAchievements(files)),
          host(RetailWorldScriptManagerOwners{session, menu, touch, events, inCutscene, worldHud, hudSprite, missionHost,
                                              reviveSlot},
               std::move(sprites)) {
        session.state = c.state;
        session.missionObject = &mission;
        auto f = mission.fields();
        f.state = c.mission;
        mission.setFields(f);
        // Mission::update state 2 keeps its intro while both message timers run.
        text.unknown8 = text.unknown12 = 1000000;
        session.flags = c.flags;
        session.byte424 = c.byte424;
        session.flag383 = c.flag383;
        session.vehicle = c.vehicle;
        host.setTutorialsEnabled(c.tutorials);
        menuHost.menuDepth = c.depth;
        if (c.message)
            hud.message176.animationId = 0; // CHudManager::isAnyMessageDisplayed: message176 first
        if (c.weapon)
            hud.weaponSelector.show();
        else
            hud.weaponSelector.hide();
        if (c.achievement)
            achievements.complete(0);
        menu.textIds[0] = c.text;
        touch.id = c.touch;
    }
    static std::string animation(const RetailAnimObject &a) {
        return fmt("%d,%g,%d", a.animation, static_cast<double>(a.frame), a.frameLimit);
    }
    std::string state() {
        return fmt("= timer=%d ach=%d failure=%d paused=%d state=%d cutscene=%d name=%s bars=%s intro=%s",
                   manager.vehicleNameTimer(), manager.achievementTimer(), manager.failure(), manager.isPaused() ? 1 : 0,
                   session.state, inCutscene ? 1 : 0, animation(host.vehicleNameAnimationObject()).c_str(),
                   animation(host.cinematicBars()).c_str(), animation(host.introAnimationObject()).c_str());
    }
    // ScriptManager::isInCinematic 0x33d04d, the playerDrives argument.
    bool inCinematic() const { return session.state >= 1 && session.state <= 6; }
};

// The K29 rows of a section: the oracle's "~" (inside a K29 method) and "vm" (Script VM) rows are not host
// calls.
std::vector<std::string> hostRows(const std::string &section) {
    std::vector<std::string> rows;
    for (const auto &row : oracleRows(section))
        if (!startsWith(row, "~ ") && !startsWith(row, "vm "))
            rows.push_back(row);
    return rows;
}

// The callee each throwing method names.
const char *strictCallee(const std::string &row) {
    if (row == "enterFailure")
        return "the s_failure block runs in its K31 owner";
    if (row == "showNextAchievement" || row == "hideAchievement")
        return "MenuManager +0x1a4 widgets[10]";
    return nullptr;
}

std::size_t compared = 0, stops = 0, unreached = 0;
void replay(ResourceFileSystem &files, RetailSprite &huds, const RetailScriptManagerSprites &sprites,
            const char *section, const Config &c) {
    // On the heap (here and below): the application owners exceed the main-thread stack in Debug.
    const auto owned = std::make_unique<Application>(files, huds, sprites, c);
    auto &app = *owned;
    const auto expected = hostRows(section);
    std::vector<std::string> rows;
    std::string stop;
    for (const auto &row : expected) {
        if (!startsWith(row, "> "))
            continue;
        if (rows.size() < expected.size() && expected[rows.size()] != row)
            break; // the native rows already differ; the comparison below reports it
        rows.push_back(row);
        const std::string step = row.substr(2);
        std::int32_t value = 0;
        try {
            if (std::sscanf(step.c_str(), "update %d", &value) == 1) {
                app.manager.update(app.vm, app.logged, value);
            } else if (step == "playerDrives -") {
                app.manager.playerDrives(app.logged, std::nullopt, app.inCinematic());
            } else if (std::sscanf(step.c_str(), "playerDrives %d", &value) == 1) {
                app.manager.playerDrives(app.logged, value, app.inCinematic());
            } else if (step == "pause") {
                app.manager.pause(app.logged);
            } else if (std::sscanf(step.c_str(), "bars %d", &value) == 1) {
                app.host.cinematicBars().setAnim(value); // Dialog's AnimObject::SetAnim(int), outside update
                continue;
            } else if (std::sscanf(step.c_str(), "intro %d", &value) == 1) {
                app.host.introAnimationObject().setAnim(value); // the intro state's SetAnim(int), outside update
                continue;
            } else {
                throw std::runtime_error(std::string(section) + ": unknown step " + step);
            }
        } catch (const std::logic_error &e) {
            rows.insert(rows.end(), app.calls.begin(), app.calls.end());
            require(!app.calls.empty(), std::string(section) + ": " + e.what());
            const auto callee = strictCallee(app.calls.back());
            require(callee && std::strstr(e.what(), callee) &&
                        (std::strstr(e.what(), "has no native owner") || app.calls.back() == "enterFailure"),
                    std::string(section) + ": " + app.calls.back() + " threw " + e.what());
            stop = app.calls.back();
            break;
        }
        rows.insert(rows.end(), app.calls.begin(), app.calls.end());
        app.calls.clear();
        rows.push_back(app.state());
    }
    std::string diff;
    const auto count = stop.empty() ? std::max(expected.size(), rows.size()) : rows.size();
    for (std::size_t i = 0; i < count; ++i) {
        const auto &e = i < expected.size() ? expected[i] : std::string("<none>");
        const auto &n = i < rows.size() ? rows[i] : std::string("<none>");
        if (e != n)
            diff += "\n  [" + std::to_string(i) + "] original: " + e + "\n      native:   " + n;
    }
    require(diff.empty(), std::string(section) + " differs from the original:" + diff);
    compared += rows.size();
    if (stop.empty()) {
        std::cout << "  " << section << ": " << rows.size() << " rows match\n";
    } else {
        ++stops;
        unreached += expected.size() - rows.size();
        std::cout << "  " << section << ": " << rows.size() << " rows match, then " << stop << " throws ("
                  << strictCallee(stop) << (stop == "enterFailure" ? "; " : " has no native owner; ")
                  << expected.size() - rows.size()
                  << " original rows after it)\n";
    }
}

void run(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    RetailSprite huds = readSprite(files, "huds.bsprite");

    // ---- ScriptManager::setup 0x33ea88: the sWindowWidth sprite choice and the loads
    require(std::string(retailScriptManagerHudSpritePath(800)) == "./cinematics_hud_2.bsprite" &&
                std::string(retailScriptManagerHudSpritePath(801)) == "./cinematics_hud.bsprite",
            "setup 0x33eafc: sWindowWidth > 800 selects cinematics_hud.bsprite");
    const auto wide = loadRetailScriptManagerSprites(files, 1024);
    const auto narrow = loadRetailScriptManagerSprites(files, 480);
    {
        const auto hud = readSprite(files, "cinematics_hud.bsprite"), hud2 = readSprite(files, "cinematics_hud_2.bsprite"),
                   intro = readSprite(files, "intro.bsprite"), chr = readSprite(files, "cinematics_char.bsprite");
        const auto same = [](const RetailSprite &a, const RetailSprite &b) {
            return a.parts.size() == b.parts.size() && a.frames.size() == b.frames.size() &&
                   a.modules.size() == b.modules.size();
        };
        require(same(wide.cinematicsHud, hud) && same(narrow.cinematicsHud, hud2) && same(wide.intro, intro) &&
                    same(wide.cinematicsChar, chr),
                "loadRetailScriptManagerSprites reads intro / cinematics_hud(_2) / cinematics_char");
        bool missing = false;
        try {
            ResourceFileSystem empty(std::filesystem::temp_directory_path() / "og216_no_assets");
            (void)loadRetailScriptManagerSprites(empty, 1024);
        } catch (const std::runtime_error &e) {
            missing = std::strstr(e.what(), "./intro.bsprite") != nullptr;
        }
        require(missing, "a missing setup sprite is a runtime_error naming it");
    }

    // ---- ScriptManager::update / pause / playerDrives against the original (og216_oracle.py main)
    const auto cfg = [](auto &&edit) {
        Config c;
        edit(c);
        return c;
    };
    replay(files, huds, wide, "idle", {});
    replay(files, huds, wide, "vehicleName", cfg([](Config &c) { c.tutorials = false; }));
    replay(files, huds, wide, "vehicleNameText", cfg([](Config &c) { c.vehicle = 9; }));
    replay(files, huds, wide, "vehicleNameShown", cfg([](Config &c) { c.vehicle = 9, c.text = 5; }));
    replay(files, huds, wide, "vehicleNameNone", {});
    replay(files, huds, wide, "cinematicBarsIn", cfg([](Config &c) { c.state = 1; }));
    replay(files, huds, wide, "cinematicTouched", cfg([](Config &c) { c.state = 1, c.touch = 3; }));
    replay(files, huds, wide, "cinematicBarsOut", cfg([](Config &c) { c.state = 3; }));
    replay(files, huds, wide, "cinematicHold", cfg([](Config &c) { c.state = 2; }));
    replay(files, huds, wide, "cinematicState4", cfg([](Config &c) { c.state = 4; }));
    replay(files, huds, wide, "cinematicState6", cfg([](Config &c) { c.state = 6; }));
    replay(files, huds, wide, "cinematicState5", cfg([](Config &c) { c.state = 5; }));
    replay(files, huds, wide, "cinematicDrives", cfg([](Config &c) { c.state = 5; }));
    replay(files, huds, wide, "failureWasted", cfg([](Config &c) { c.flags = 0x4000; }));
    replay(files, huds, wide, "failureMission", cfg([](Config &c) { c.flags = 0x6000, c.mission = 6; }));
    replay(files, huds, wide, "failureBusted", cfg([](Config &c) { c.byte424 = true; }));
    replay(files, huds, wide, "failureExempt", cfg([](Config &c) { c.flags = 0x6000; }));
    replay(files, huds, wide, "achievement", cfg([](Config &c) { c.achievement = true; }));
    replay(files, huds, wide, "achievementPause", cfg([](Config &c) { c.achievement = true; }));
    const auto tutorial = [](auto &&edit) {
        Config c;
        c.depth = 0, c.weapon = true;
        edit(c);
        return c;
    };
    replay(files, huds, wide, "weaponTutorial", tutorial([](Config &) {}));
    replay(files, huds, wide, "weaponTutorialMission4", tutorial([](Config &c) { c.mission = 4; }));
    replay(files, huds, wide, "weaponTutorialMessage", tutorial([](Config &c) { c.message = true; }));
    replay(files, huds, wide, "weaponTutorialShown", tutorial([](Config &c) { c.flag383 = true; }));
    replay(files, huds, wide, "weaponTutorialHidden", tutorial([](Config &c) { c.weapon = false; }));
    replay(files, huds, wide, "weaponTutorialMission2", tutorial([](Config &c) { c.mission = 2; }));
    replay(files, huds, wide, "weaponTutorialDisabled", tutorial([](Config &c) { c.tutorials = false; }));
    replay(files, huds, wide, "weaponTutorialNameTimer", tutorial([](Config &) {}));
    replay(files, huds, wide, "intro", {});

    // ---- the callee bodies the traces do not separate
    {
        const auto owned = std::make_unique<Application>(files, huds, wide, Config{});
        auto &app = *owned;
        // setup 0x33ebac: VirtualButton(+0x20, frame 1, skip 0x12, hand false), then hide.
        auto &skip = app.host.skipButton();
        require(!skip.isVisible() && skip.frame == 1 && skip.buttonType == 0x12, "setup: the hidden skip VirtualButton");
        app.touch.id = 4;
        require(app.host.skipButtonTouched() && app.touch.regions.size() == 1 && app.touch.regions[0] == skip.touchRegion,
                "skipButtonTouched: getTouchIDInitiatedInRegion(skip getTouchRegion) != -1");
        app.touch.id = -1;
        require(!app.host.skipButtonTouched(), "skipButtonTouched: -1 is no touch");
        app.host.updateSkipButton();
        require(app.touch.regions.size() == 2, "VirtualButton::update of the hidden skip button reads no touch");
        app.host.checkScreenPress();
        require(app.missionHost.screenPresses == 1, "checkScreenPress is the K30 host's ScriptManager::checkScreenPress");
        // CHudManager::isAnyMessageDisplayed: either message.
        require(!app.host.hudMessageDisplayed(), "no HUD message");
        app.hud.message172.animationId = 12;
        require(app.host.hudMessageDisplayed(), "message172 displayed");
        app.hud.message172.animationId = -1;
        app.hud.message176.animationId = -2;
        require(app.host.hudMessageDisplayed(), "message176 displayed");
        // MenuManager::setText(eText, int, 0) / getTextId; bIsInCutscene; +0x4e.
        app.host.setText(0, 33);
        require(app.host.textId(0) == 33 && app.menuHost.texts.back() == "string 33", "setText(0, 33) / getTextId(0)");
        app.host.setInCutscene();
        require(app.inCutscene, "setInCutscene stores bIsInCutscene = 1");
        require(app.host.tutorialsEnabled(), "+0x4e: the ScriptManager ctor stores 1");
        app.host.setTutorialsEnabled(false);
        require(!app.host.tutorialsEnabled(), "+0x4e: OptionGameSettings::Notify / SaveGame block 3");
        // SetAnim(id, 0): the frame limit is 0 (SetAnim(int) leaves it).
        app.host.setBarsAnimation(1);
        require(app.host.barsAnimation() == 1 && app.host.cinematicBars().frameLimit == 0, "setBarsAnimation(1)");
        // OG-650: showWeaponTutorial's callees, the oracle's "~ setTutorialIds 0x3074 0x3075", "~ push Tutorial 1",
        // "~ blink 6" and "~ flag383 1" rows (weaponTutorial).
        app.hud.weaponSelector.show();
        app.menu.menuTimeMs = 5;
        app.session.setStateRows.clear();
        app.host.showWeaponTutorial();
        std::int32_t firstId = 0, secondId = 0;
        app.menu.getTutorialIds(firstId, secondId);
        require(firstId == 0x3074 && secondId == 0x3075 && app.menuHost.pushed == std::vector<std::string>{"Tutorial"} &&
                    app.menu.menuTimeMs == 0 && (app.hud.weaponSelector.flags & 16u) && app.session.flag383 &&
                    app.session.setStateRows == std::vector<std::string>{"setPlayerFlag383"},
                "showWeaponTutorial: setTutorialIds(0x3074, 0x3075), push(\"Tutorial\", true), blink(6), +0x17f = 1");
        // The strict stops throw before any effect.
        const auto before = app.state();
        for (const auto &[name, f] : std::vector<std::pair<const char *, std::function<void()>>>{
                 {"showNextAchievement", [&] { app.host.showNextAchievement(); }},
                 {"hideAchievement", [&] { app.host.hideAchievement(); }}}) {
            const auto message = thrown(f);
            require(std::strstr(message.c_str(), strictCallee(name)) != nullptr, std::string(name) + " throws: " + message);
        }
        require(app.state() == before, "the strict stops change nothing");
        // OG-266: the s_failure block has one owner, K31: enterFailure forwards to it (no K29 effect).
        app.reviveSlot.replayStop = false;
        const auto failuresBefore = app.reviveSlot.failures;
        require(thrown([&] { app.host.enterFailure(); }).empty() && app.reviveSlot.failures == failuresBefore + 1 &&
                    app.state() == before,
                "enterFailure forwards to the K31 s_failure block owner");
        // setState 0x33f204: an unchanged ScriptManager +0x10 returns at once (no throw, no effect).
        require(thrown([&] { app.host.setManagerState(app.session.state); }).empty() && app.state() == before,
                "setManagerState(+0x10) is setState's unchanged-state return");
        // ScriptManager +0x3c NULL: the original dereferences it.
        app.session.missionObject = nullptr;
        require(std::strstr(thrown([&] { (void)app.host.missionState(); }).c_str(), "ScriptManager::loadMissions") &&
                    std::strstr(thrown([&] { app.host.missionUpdate(16); }).c_str(), "ScriptManager::loadMissions"),
                "missionState / missionUpdate without a Mission throw");
    }
    {
        // IsAnimOver on animation -1: the parts table's parts[n - 2].y is the record's frame count.
        const auto check = [&](RetailScriptManagerSprites sprites, const char *expected) {
            const auto owned = std::make_unique<Application>(files, huds, sprites, Config{});
            auto &app = *owned;
            const auto message = thrown([&] { (void)app.host.barsAnimationOver(); });
            require(expected ? std::strstr(message.c_str(), expected) != nullptr : message.empty(),
                    std::string("barsAnimationOver on -1: ") + message);
        };
        require(wide.cinematicsHud.parts[wide.cinematicsHud.parts.size() - 2].y == 0 &&
                    narrow.cinematicsHud.parts[narrow.cinematicsHud.parts.size() - 2].y == 0,
                "cinematics_hud(_2): the -1 record's frame count is 0");
        check(wide, nullptr);
        check(narrow, nullptr);
        auto counted = wide;
        counted.cinematicsHud.parts[counted.cinematicsHud.parts.size() - 2].y = 3;
        check(counted, "reads animation frames the -1 record selects");
    }
    {
        // +0x40: owned by K31; updateRevive forwards the elapsed time and returns the slot owner's result.
        const auto owned = std::make_unique<Application>(files, huds, wide, Config{});
        auto &app = *owned;
        app.reviveSlot.calls.clear();
        require(!app.host.updateRevive(16), "updateRevive: the slot owner's false");
        app.reviveSlot.result = true;
        require(app.host.updateRevive(33), "updateRevive: the slot owner's true");
        require(app.reviveSlot.calls == std::vector<std::int32_t>{16, 33}, "updateRevive forwards to the +0x40 owner");
    }
    {
        // +0x4e: single owner, ScriptManager ctor 0x33cfc6 stores 1.
        const auto owned = std::make_unique<Application>(files, huds, wide, Config{});
        auto &app = *owned;
        require(app.host.tutorialsEnabled(), "+0x4e: ctor value 1");
        app.host.setTutorialsEnabled(false);
        require(!app.host.tutorialsEnabled(), "+0x4e: the writers' entry");
        // OG-398: with the application's word (RetailWorldScriptManagerOwners::tutorials) the host reads and writes it.
        RetailScriptManagerTutorialsWord word;
        RetailWorldScriptManagerHost forwarded(
            RetailWorldScriptManagerOwners{app.session, app.menu, app.touch, app.events, app.inCutscene, app.worldHud,
                                           app.hudSprite, app.missionHost, app.reviveSlot, &word},
            wide);
        require(forwarded.tutorialsEnabled() && word.tutorialsEnabled(), "+0x4e: the application word starts 1");
        word.setTutorialsEnabled(false);
        require(!forwarded.tutorialsEnabled(), "+0x4e: the host reads the application word");
        forwarded.setTutorialsEnabled(true);
        require(word.tutorialsEnabled() && !app.host.tutorialsEnabled(), "+0x4e: the host writes the application word");
    }
    {
        // The K31 production RetailWorldScriptManagerObjects is an adapter over this host's setup objects.
        const auto owned = std::make_unique<Application>(files, huds, wide, Config{});
        auto &app = *owned;
        RetailWorldScriptManagerSetupObjects objects([&app]() -> RetailWorldScriptManagerHost & { return app.host; });
        require(objects.skipButton() == &app.host.skipButton(), "K31 skipButton is the K29 +0x48 VirtualButton");
        require(&objects.introAnimation() == &app.host.introAnimationObject(), "K31 introAnimation is K29 +0x28");
        require(objects.introSprite() == &app.host.sprites().intro, "K31 introSprite is K29 +0x1c");
        require(&objects.characterAnimation() == &app.host.characterAnimation(), "K31 characterAnimation is K29 +0x38");
        require(objects.skipButton()->frame == 1 && app.host.skipButton().buttonType == 0x12 &&
                    !objects.skipButton()->isVisible(),
                "the +0x48 VirtualButton: frame 1, type 0x12, hidden by setup");
    }
    {
        // OG-327: ScriptManager::setState 0x33f1ed against its disassembly (llvm-objdump --mcpu=arm1136jf-s on
        // libsanangeles.so; the decomp body is ScriptManager.cpp _ZN13ScriptManager8setStateENS_5StateE). The
        // jump table 0x42f270 (`cmp r2, #6; bls 0x33f228`): 0 -> 0x33f3fa, 1 -> 0x33f430, 2 / 5 -> 0x33f214,
        // 3 / 6 -> 0x33f3c6, 4 -> 0x33f234; above 6 -> 0x33f214. Every arm ends in `str r3, [r2, #0x10]` 0x33f218.
        // Rows: the session rows in call order; the host's own objects (bIsInCutscene, +0x2c, +0x48, the K11
        // HUD, MenuManager::setText(3, ...)) are checked after the call.
        const std::vector<std::string> enter = {
            "playerClearTarget",            // 0x33f264 PlayerTest::_SetTarget(s_playerTest, 0, false)
            "playerGoToIdle",               // 0x33f26e Character::goToIdle(s_playerTest + 4)
            "setCameraTouchScreenInputs 0", // 0x33f278
            "cameraUpdateUpVector 0",       // 0x33f282 (r1 = literal 0x33f4b8 = 0.0f)
            "lockControls",                 // 0x33f288 CControlManager::lock(Application +0x48)
            "storeWantedLevel",             // 0x33f292
            "resetWantedLevel",             // 0x33f298
            "lockWantedLevel 0",            // 0x33f2a0 (r1 = 0)
            "forceDespawn 3",               // 0x33f2a6
            "forceDespawn 5",               // 0x33f2ac
            "playerHasLastUsedVehicle"};    // 0x33f2b8 s_playerTest +0x13c
        const auto rows = [](std::vector<std::string> head, std::initializer_list<const char *> tail) {
            head.insert(head.end(), tail.begin(), tail.end());
            return head;
        };
        struct Case {
            const char *name;
            std::int32_t from, to;
            bool skipped, lastUsedVehicle;
            std::vector<std::string> expected;
        };
        const std::vector<Case> cases = {
            // 0x33f3fa: CHudManager::show, setTouchScreenInputs(1), vt+0x98(-1, 1, 0, 0, 0), CControlManager::unlock.
            {"State0", 3, 0, false, false,
             {"setCameraTouchScreenInputs 1", "playerSetNextAnimation -1", "unlockControls", "setCinematicState 0"}},
            {"State1", 0, 1, false, false, rows(enter, {"setCinematicState 1"})},
            {"State4", 0, 4, false, false, rows(enter, {"setCinematicState 4"})},
            // 0x33f2be: a non-NULL +0x13c enters the relocation block, whose every exit is the store (OG-650).
            {"State1 lastUsedVehicle", 0, 1, false, true, rows(enter, {"relocateLastUsedVehicle", "setCinematicState 1"})},
            {"State4 lastUsedVehicle", 0, 4, false, true, rows(enter, {"relocateLastUsedVehicle", "setCinematicState 4"})},
            // 0x33f3c6: hideSkipButton; +0x4d clear: unlock, restore, +0x179 = 0, bIsInCutscene = 0.
            {"State3", 1, 3, false, false,
             {"cutsceneSkipped", "unlockWantedLevel", "restoreWantedLevel", "clearPlayerUnknown377", "setCinematicState 3"}},
            // 0x33f490: +0x4d set: resumeBlockingCommands, +0x4d = 0, then 0x33f3d6.
            {"State6 skipped", 4, 6, true, false,
             {"cutsceneSkipped", "resumeBlockingCommands", "clearCutsceneSkipped", "unlockWantedLevel",
              "restoreWantedLevel", "clearPlayerUnknown377", "setCinematicState 6"}},
            {"State2", 1, 2, false, false, {"setCinematicState 2"}},
            {"State5", 4, 5, false, false, {"setCinematicState 5"}},
            {"State7", 0, 7, false, false, {"setCinematicState 7"}},
            // 0x33f204: an unchanged +0x10 returns before the switch (no store).
            {"unchanged", 4, 4, false, false, {}},
        };
        for (const auto &c : cases) {
            Config config;
            config.state = c.from;
            const auto owned = std::make_unique<Application>(files, huds, wide, config);
            auto &app = *owned;
            app.hudPlayer.walking = true;
            app.session.skipped = c.skipped;
            app.session.lastUsedVehicle = c.lastUsedVehicle;
            app.inCutscene = c.from != 0;
            app.host.cinematicBars().setAnim(2);
            app.menu.textIds[3] = 7;
            if (c.from == 1 || c.from == 4)
                app.host.skipButton().show();
            const auto before = app.state();
            const auto hudVisible = app.hud.isVisible();
            const auto message = thrown([&] { app.host.setManagerState(c.to); });
            std::string diff;
            for (std::size_t i = 0; i < std::max(c.expected.size(), app.session.setStateRows.size()); ++i) {
                const auto e = i < c.expected.size() ? c.expected[i] : std::string("<none>");
                const auto n = i < app.session.setStateRows.size() ? app.session.setStateRows[i] : std::string("<none>");
                if (e != n)
                    diff += "\n  [" + std::to_string(i) + "] disassembly: " + e + "\n      native:      " + n;
            }
            require(diff.empty(), std::string("setState ") + c.name + " rows:" + diff);
            require(message.empty(), std::string("setState ") + c.name + ": " + message);
            require(app.session.state == c.to, std::string("setState ") + c.name + ": +0x10 store");
            const auto &skip = app.host.skipButton();
            if (c.to == 0) {
                require(!app.inCutscene && app.hud.isVisible(), "setState State0: CHudManager::show (bIsInCutscene = 0)");
            } else if ((c.to == 1 || c.to == 4) && c.from != c.to) {
                require(app.inCutscene && !app.hud.isVisible() && skip.isVisible() && app.menu.textIds[3] == 0x1028 &&
                            app.host.cinematicBars().animation == (c.to == 4 ? -1 : 2),
                        std::string("setState ") + c.name + ": bIsInCutscene, +0x2c (State4: animation = -1), "
                                                             "CHudManager::hide, showSkipButton (setText(3, 0x1028))");
            } else if (c.to == 3 || c.to == 6) {
                require(!app.inCutscene && !skip.isVisible() && app.menu.textIds[3] == -1 && !app.session.skipped &&
                            app.host.cinematicBars().animation == 2 && app.hud.isVisible() == hudVisible,
                        std::string("setState ") + c.name + ": hideSkipButton (setText(3, -1)), +0x4d = 0, bIsInCutscene = 0");
            } else {
                require(app.inCutscene == (c.from != 0) && app.menu.textIds[3] == 7 &&
                            app.host.cinematicBars().animation == 2 && app.hud.isVisible() == hudVisible &&
                            (c.from == c.to ? app.state() == before : true),
                        std::string("setState ") + c.name + ": the store only");
            }
        }
        std::cout << "  ScriptManager::setState 0x33f1ed: " << cases.size()
                  << " transitions match the disassembly (jump table 0x42f270)\n";
    }
    {
        // OG-650: the relocation body (0x33f2c0..0x33f48e) and its SpawnPoint walk against the disassembly.
        struct Roots {
            struct Root {
                bool parked;
                std::array<float, 3> position;
                bool neighbors;
            };
            std::vector<Root> roots;
            mutable std::vector<std::size_t> asked;
            std::size_t count() const { return roots.size(); }
            bool parkedCar(std::size_t i) const { return roots[i].parked; }
            std::array<float, 3> position(std::size_t i) const { return roots[i].position; }
            bool hasCloseNeighbors(std::size_t i) const { return asked.push_back(i), roots[i].neighbors; }
        };
        const Roots roots{{{false, {1, 0, 0}, false},     // 0x33f352: not type 11
                           {true, {500, 0, 0}, true},     // the nearest parked point, with a neighbour
                           {true, {3000, 0, 0}, false},   // kept
                           {true, {-3000, 0, 0}, false},  // 0x33f3ae: the same distance is not nearer
                           {true, {0, 2000, 2900}, false}, // farther in 3D only
                           {true, {0, 0, 2000}, false}}}; // nearer by its Z
        require(retailNearestFreeParkedCarPoint(roots, {0, 0, 0}) == std::optional<std::size_t>{5} &&
                    roots.asked == std::vector<std::size_t>{1, 2, 5},
                "0x33f33c..0x33f3c4: 3D distance, hasCloseNeighbors only for a first or nearer point, the first of a tie");
        require(!retailNearestFreeParkedCarPoint(Roots{{{true, {}, true}}}, {0, 0, 0}), "no free point");
        struct World {
            bool visible, driver;
            std::int32_t mission;
            bool name, release;
            std::optional<int> point;
            std::string &log;
            bool sceneNodeVisible() const { return log += "visible ", visible; }
            bool hasDriver() const { return log += "driver ", driver; }
            std::int32_t missionState() const { return log += "mission ", mission; }
            bool named() const { return log += "name ", name; }
            bool released() const { return log += "flags ", release; }
            std::optional<int> nearestFreePoint() const { return log += "search ", point; }
            void place(int value) const { log += "place " + std::to_string(value); }
        };
        using R = RetailLastUsedVehicleRelocation;
        const auto expect = [](R result, const char *rows, bool visible, bool driver, std::int32_t mission, bool name,
                               bool release, std::optional<int> point) {
            std::string log;
            require(retailRelocateLastUsedVehicle(World{visible, driver, mission, name, release, point, log}) == result &&
                        log == rows,
                    std::string("the relocation block's reads: expected ") + rows + ", ran " + log);
        };
        expect(R::hidden, "visible ", false, true, 4, true, false, 7);
        expect(R::driverInMission, "visible driver mission ", true, true, 4, false, true, 7);
        expect(R::notReleased, "visible driver mission name flags ", true, true, 3, true, false, 7);
        expect(R::noFreePoint, "visible driver name search ", true, false, 4, false, false, std::nullopt);
        expect(R::relocated, "visible driver name flags search place 7", true, false, 4, true, true, 7);
        expect(R::relocated, "visible driver name search place 7", true, false, 4, false, false, 7);
    }
    std::cout << "world_host_script_manager: " << compared << " rows match the original; " << stops
              << " sections stop at a host method with no native owner (" << unreached << " original rows after them)\n";
}

// ---------------------------------------------------------------- OG-650: the host over a loaded RetailWorldSession
// The session rig of tests/retail_script_manager_draw.cpp (OG-365): every world object is the production one; the
// media backend, the MenuManager's MenuFX and the HUD control binding are doubles.
namespace loaded {
struct RigMedia final : StrictMediaBackend {
    bool mediaPlaying(int) const override {
        return false;
    }
    bool playing(unsigned) const override {
        return false;
    }
    float volume(unsigned) const override {
        return 0;
    }
    void pump() override {}
    void stopAll() override {}
    void playBig(unsigned, float, bool) override {}
    void stopBig(unsigned) override {}
};
// MenuManager's K42 host: a stack of pushed state names (no MenuFX, no text fields).
struct RigMenuHost final : StrictMenuHost {
    std::vector<std::string> stack;
    int refreshes = 0;
    RetailFxRef findText(const char *) override { return nullptr; }
    const char *string(std::int32_t) override { return ""; }
    std::int32_t depth() override { return static_cast<std::int32_t>(stack.size()); }
    void playSound(std::int32_t) override {}
    void pushState(const char *name) override { stack.push_back(name); }
    void refreshCurrentState() override { ++refreshes; }
};
RetailWorldSession &bound(RetailWorldSession *session, const char *facade) {
    if (!session)
        throw std::logic_error(std::string(facade) + " used before the session is bound");
    return *session;
}
struct SessionVehicleSceneFiltering final : RetailVehicleSceneTextureFiltering {
    RetailWorldSession *session = nullptr;
    void setMaterialFiltering(RetailActorSceneNode &node, bool bilinear, bool trilinear) override {
        auto *k04 = session ? session->playerContextHost() : nullptr;
        if (!k04)
            retailWorldSessionReach("K04", "GS3DStuff::SetMaterialFiltering texture filters (K08)");
        k04->setMaterialFiltering(node, bilinear, trilinear);
    }
};
struct RigExplosionHost final : RetailExplosionHost {
    RetailWorldSession *session = nullptr;
    RetailWorldExplosion &k15() { return bound(session, "RetailExplosionHost").explosionHost(); }
    std::vector<RetailEffectObject> queryOwners(float lx, float ly, float ux, float uy) override { return k15().queryOwners(lx, ly, ux, uy); }
    RetailEffectPoint objectPosition(RetailEffectObject o) override { return k15().objectPosition(o); }
    void objectApplyDamage(RetailEffectObject o, std::int32_t a, RetailEffectObject s, bool f) override { k15().objectApplyDamage(o, a, s, f); }
    std::int32_t objectCategory(RetailEffectObject o) override { return k15().objectCategory(o); }
    std::uint32_t objectFlags240(RetailEffectObject o) override { return k15().objectFlags240(o); }
    std::int32_t objectHealth(RetailEffectObject o) override { return k15().objectHealth(o); }
    std::uint32_t objectFlags4(RetailEffectObject o) override { return k15().objectFlags4(o); }
    void storeObjectFlags4(RetailEffectObject o, std::uint32_t v) override { k15().storeObjectFlags4(o, v); }
    void *objectSceneNode(RetailEffectObject o) override { return k15().objectSceneNode(o); }
    void *objectShadowNode(RetailEffectObject o) override { return k15().objectShadowNode(o); }
    bool objectIsPlayer(RetailEffectObject o) override { return k15().objectIsPlayer(o); }
    RetailEffectObject lockTarget() override { return k15().lockTarget(); }
    void lockClearTarget() override { k15().lockClearTarget(); }
    void setNodeVisible(void *n, bool v) override { k15().setNodeVisible(n, v); }
    void loadExplosion(RetailExplosionGlobals &g) override { k15().loadExplosion(g); }
    void setNodePosition(void *n, const RetailEffectPoint &p) override { k15().setNodePosition(n, p); }
    void updateNodeAbsolutePosition(void *n, bool r) override { k15().updateNodeAbsolutePosition(n, r); }
    void setMaterialFlag(void *n, std::uint32_t f, bool v) override { k15().setMaterialFlag(n, f, v); }
    bool restartExplosionTimeline(void *n) override { return k15().restartExplosionTimeline(n); }
};
struct StrictPlayerRespawn final : RetailPlayerRespawn {
    void respawn() override { retailWorldSessionReach("K04", "PlayerTest::Respawn 0x3049e5 (K28 LoadAndApply)"); }
};
struct RigHudControls final : RetailWorldHudControls { // K25: the control binding's words are not read here
    void analogStickMode(std::int32_t) override {}
    void enableAccelerometer() override {}
    void disableAccelerometer() override {}
};
// OG-355: the application's K05 combat view (vulkan.cpp ApplicationWorld::PlayerCombat) over the session.
struct SessionPlayerCombat final : RetailPlayerCombatSource {
    RetailWorldSession *session = nullptr;
    std::unique_ptr<RetailWorldPlayerCombat> source;
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &player) override {
        auto &s = bound(session, "RetailPlayerCombatSource");
        if (!source)
            source = std::make_unique<RetailWorldPlayerCombat>(RetailWorldPlayerCombatOwners{
                s.characterCombat(), s.characterGlobals(), s.combatGlobals(), *s.playerFrame(), s.npcHost(),
                *s.playerScript()});
        return source->playerCombat(player);
    }
};
struct Hosts {
    StrictWeaponReloadSound reloadSound;
    RigExplosionHost explosion;
    SessionVehicleSceneFiltering vehicleSceneFiltering;
    RigHudControls hudControls;
    SessionPlayerCombat combat;
    StrictPlayerRespawn respawn;
    RigMenuHost menuHost;
    void bind(RetailWorldSession &session) {
        explosion.session = &session;
        combat.session = &session;
        vehicleSceneFiltering.session = &session;
    }
};
// A fresh %TEMP% save directory, removed on every exit path (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og650_world_host_script_manager"); }

struct Application {
    session_test::SteppedClock clock;
    // OG-367: the device's irr::os::Timer virtual timer (CIrrDeviceStub's initTimer 0x1e095c) over the device clock,
    // borrowed by the session (RetailWorldSessionOwners::virtualTimer) for Application::_Draw's scene update.
    RetailVirtualTimer virtualTimer{clock};
    ResourceFileSystem files;
    Hosts hosts;
    StateMachine stateMachine;
    RetailSpriteGlobals spriteGlobals;
    RetailApplicationLoadingScreen loadingScreen{files, spriteGlobals};
    RetailAudio audio;
    RetailCameraManager camera;
    RetailMainMenuState mainMenu;
    RetailMaterialRendererRegistry materialRenderers;
    std::shared_ptr<RetailMaterialRenderer> gameSwfRenderer;
    std::shared_ptr<RetailMaterialRenderer> applicationMaterialRenderer = retailCreateApplicationMaterialRenderer();
    RetailMenuManager menu{hosts.menuHost};
    Win32TouchInput touch{480, 320};
    RetailSprite hudSprites = readSprite(files, "huds.bsprite");
    RetailHud hud{hudSprites};
    bool inCutscene = false;
    RetailIrrlichtRandomizer randomizer;
    RetailRandom48 random;
    RetailFailureCutsceneStatics failure;
    RetailWorldSession *session = nullptr;
    RetailWorldSession &requireSession() {
        if (!session)
            throw std::logic_error("RetailWorldAi reached before the session exists");
        return *session;
    }
    RetailWorldSessionAiParts aiParts{[this]() { return session; }};
    RetailWorldAi ai{RetailWorldAiOwners{
        [this]() -> RetailEventManager & { return requireSession().host().events(); },
        [this]() { return requireSession().player().get(); },
        [this]() -> RetailWantedLevelManager & { return requireSession().host().wantedInstance(); },
        [this]() { requireSession().host().processWantedLevel(); },
        [this]() { return requireSession().host().inCinematic(); },
        [this]() { return requireSession().loader().manager(); },
        [this]() -> RetailLevelObjectTables & { return requireSession().tables(); },
        [this]() { return requireSession().terrain(); },
        [this]() -> RetailScenePoolTimer & { return requireSession().timer(); }, random,
        aiParts.dependencies()}};
    RetailVideoDriverOptions driverOptions;
    RetailVideoDriverState driver{files};
    RetailGS3DOrientation orientation{driver.orientation};
    std::int32_t targetFrameRate = -1;
    bool drawAll = false; // Application +0x68 (OG-358: the session host's SetDrawAll target)
    explicit Application(const std::filesystem::path &directory)
        : files(directory, freshSaves()), audio(readRetailSoundIndex(files), std::make_unique<RigMedia>()) {
        retailCreateMaterialRenderers(materialRenderers);
        require(retailRenderHandlerMaterialRenderer(materialRenderers, gameSwfRenderer) == 27,
                "The GameSWF renderer is not id 27");
    }
    RetailWorldSessionOwners owners() {
        return RetailWorldSessionOwners{files,
                                        480,
                                        driverOptions,
                                        targetFrameRate,
                                        audio,
                                        camera,
                                        mainMenu,
                                        materialRenderers,
                                        applicationMaterialRenderer,
                                        menu,
                                        touch,
                                        hud,
                                        inCutscene,
                                        hosts.hudControls,
                                        randomizer,
                                        random,
                                        failure,
                                        hosts.reloadSound,
                                        hosts.explosion,
                                        ai,
                                        hosts.vehicleSceneFiltering,
                                        hosts.combat,
                                        hosts.respawn,
                                        driver,
                                        orientation,
                                        RetailWorldSessionMissionOwners{hudSprites,
                                                                       [] { return std::array<std::int32_t, 2>{480, 320}; },
                                                                       [](bool) { retailWorldSessionReach("K42", "MenuRuntime::setDialogArrow"); }},
                                        stateMachine,
                                        loadingScreen,
                                        &clock,
                                        &drawAll,
                                        &virtualTimer};
    }
};

void load(Application &app, RetailWorldSession &session) {
    app.orientation.initWin32();
    std::int32_t updates = 0;
    bool switched = false;
    session.enterLoading();
    // GSLoading's steps until GS3DStuff replaces it, then one GS3DStuff::update (tests/world_session.cpp).
    for (; updates < 40; ++updates) {
        const bool last = switched;
        session.virtualTimer().tick();
        const bool now = session.update(33.0);
        if (!now) { // Application::_Draw: the root walk, then drawAll once load step 13 set +0x68
            session.boundary().updateScene(-123456.0f, false, session.virtualTimer());
            if (app.drawAll)
                session.boundary().sceneManager().drawAll(session.boundary().sceneDrawAllHost());
        }
        app.clock.now += 33;
        switched = switched || now;
        if (last)
            break;
    }
    require(switched && session.gameState() && session.host().scripts() && session.host().mission() && session.player() &&
                session.octTree() && session.spawnPoints(),
            "the world load reaches GS3DStuff with the Script VM, the Mission, the Player and the SpawnPoints");
}

// Mission +0x0 state (Mission::getState 0x335c99).
void missionState(RetailWorldSession &session, std::int32_t state) {
    auto fields = session.host().mission()->fields();
    fields.state = state;
    session.host().mission()->setFields(fields);
}

// ScriptManager::update 0x33f708..0x33f784 on the session's owners.
void weaponTutorial(Application &app, RetailWorldSession &session) {
    auto &host = session.scriptManagerHost();
    auto &player = *session.player();
    RetailScriptManager manager; // no name timer, no achievement timer
    RetailScriptVm vm{{}};       // no running script: the update's own statements only
    session.host().setCinematicState(0);
    missionState(session, 0);
    app.hud.weaponSelector.hide();
    player.flag383 = false;
    manager.update(vm, host, 16);
    require(app.hosts.menuHost.stack.empty() && !player.flag383, "no weapon tutorial while the weapon button is hidden");
    app.hud.weaponSelector.show();
    app.hud.weaponSelector.blink(false, false);
    const auto before = app.hud.weaponSelector.flags;
    app.menu.menuTimeMs = 5;
    manager.update(vm, host, 16);
    std::int32_t first = 0, second = 0;
    app.menu.getTutorialIds(first, second);
    require(first == 0x3074 && second == 0x3075, "0x33f760: MenuManager::setTutorialIds(0x3074, 0x3075)");
    require(app.hosts.menuHost.stack == std::vector<std::string>{"Tutorial"} && app.hosts.menuHost.refreshes == 1 &&
                app.menu.menuTimeMs == 0,
            "0x33f76e: MenuManager::push(\"Tutorial\", true)");
    require(app.hud.weaponSelector.flags != before && (app.hud.weaponSelector.flags & 16u),
            "0x33f778: CHudManager::blink(6) blinks the weapon button");
    require(player.flag383, "0x33f782: PlayerTest +0x17f = 1");
    // The menu closed: +0x17f keeps the tutorial from coming back.
    app.hosts.menuHost.stack.clear();
    manager.update(vm, host, 16);
    require(app.hosts.menuHost.stack.empty(), "0x33f748: the weapon tutorial is shown once (PlayerTest +0x17f)");
    std::cout << "  ScriptManager::update's weapon tutorial runs on the loaded session\n";
}

struct Place {
    std::array<float, 3> position;
    RetailSceneQuaternion rotation;
};
Place placeOf(RetailVehicle &vehicle) { return {vehicle.getPosition(), vehicle.sceneNode()->root().rotation()}; }
bool same(const Place &a, const Place &b) { return a.position == b.position && a.rotation == b.rotation; }

// ScriptManager::setState 0x33f2b0..0x33f48e on the session's owners. The car is the one Menus::ServiceCarRental
// (0x2eb12d) builds and stores in PlayerTest +0x13c.
void lastUsedVehicle(Application &, RetailWorldSession &session) {
    auto &host = session.scriptManagerHost();
    auto &player = *session.player();
    auto &points = *session.spawnPoints();
    missionState(session, 0);
    session.host().setCinematicState(0);
    // PlayerTest::teleportTo 0x304895 to a SpawnPoint: the Player stands on the heightmap (the car copies its triangle).
    {
        const auto &start = points.point(0);
        RetailPlayerTeleportTarget target;
        target.rotation = start.rotation();
        target.position = start.position();
        target.material = start.materialId();
        target.triangle = start.triangleId();
        player.teleportTo(target);
    }
    retailWorldMenuRentVehicle(session, 36);
    require(static_cast<bool>(player.lastUsedVehicle), "the rented car is PlayerTest +0x13c");
    auto &vehicle = dynamic_cast<RetailVehicle &>(player.objectWords().require(player.lastUsedVehicle, "test"));
    const auto rented = placeOf(vehicle);
    // The nearest free type-11 SpawnPoint over s_spawnPoints' objects, every point's neighbours tested (the port tests
    // only a nearer one's, as the original).
    const auto nearest = [&]() -> const RetailSpawnPoint * {
        const auto from = player.getPosition();
        const RetailSpawnPoint *best = nullptr;
        float distance = 0;
        for (std::size_t i = 0; i < points.pointCount(); ++i) {
            const auto &point = points.point(i);
            if (points.spawnConstants(point.spawnGroup())->type != 11 || point.hasCloseNeighbors())
                continue;
            float d = 0;
            for (int k = 0; k < 3; ++k)
                d += (from[k] - point.position()[k]) * (from[k] - point.position()[k]);
            if (!best || d < distance)
                best = &point, distance = d;
        }
        return best;
    };
    const auto cinematic = [&](std::int32_t state) {
        session.host().setCinematicState(0);
        host.setManagerState(state);
        require(session.host().cinematicState() == state, "setState stores +0x10 after the relocation block");
    };
    const auto clear = vehicle.flags() & ~0x400u;
    // 0x33f2e0..0x33f2ea, 0x33f434: a named car without +4 & 0x400 stays.
    vehicle.storeFlags4(clear);
    require(vehicle.name() && *vehicle.name(), "the rented car keeps its metatype name");
    cinematic(1);
    require(same(placeOf(vehicle), rented), "0x33f43c: a named car without +4 & 0x400 stays");
    // 0x33f2d8, 0x33f43e..0x33f44e: a driver and Mission::getState() == 4.
    vehicle.storeFlags4(clear | 0x400u);
    vehicle.setDriver(&player, nullptr);
    missionState(session, 4);
    cinematic(4);
    require(same(placeOf(vehicle), rented), "0x33f44e: a driven car in Mission state 4 stays");
    vehicle.setDriver(nullptr, nullptr);
    missionState(session, 0);
    // 0x33f2ca: a hidden scene node.
    vehicle.sceneNode()->root().setVisible(false);
    cinematic(1);
    require(same(placeOf(vehicle), rented), "0x33f2ce: a car whose scene node is hidden stays");
    vehicle.sceneNode()->root().setVisible(true);
    // forceDespawn(3) keeps the +0x13c car (+4 & 0x400) and it moves.
    const auto relocated = [&](std::int32_t state, const char *what) {
        const auto *best = nearest();
        require(best != nullptr, "the retail city has a free parked-car SpawnPoint");
        // Neighbouring points can share a rotation: turn the car away first, so vt+0x48 SetRotation is seen.
        vehicle.setRotation(retailLevelObjectRotation({0, 0, 37}));
        require(!(placeOf(vehicle).rotation == best->rotation()), "the car starts turned away from the point");
        auto expected = best->position();
        const auto was = placeOf(vehicle);
        expected[2] = session.vehiclePhysics().height(vehicle, expected);
        cinematic(state);
        const auto now = placeOf(vehicle);
        std::cout << "  " << what << ": " << was.position[0] << ' ' << was.position[1] << ' ' << was.position[2] << " to "
                  << now.position[0] << ' ' << now.position[1] << ' ' << now.position[2] << " (point Z "
                  << best->position()[2] << ")\n";
        require(!same(was, now) && now.position == expected && now.rotation == best->rotation(),
                std::string("0x33f454..0x33f48e: ") + what + " moves to the nearest free type-11 SpawnPoint");
    };
    relocated(1, "a released car (+4 & 0x400)");
    // A driver outside Mission state 4 does not stop it; an unnamed (traffic) car needs no 0x400.
    vehicle.setDriver(&player, nullptr);
    vehicle.releaseName();
    vehicle.storeFlags4(vehicle.flags() & ~0x400u);
    relocated(4, "an unnamed driven car in Mission state 0");
    vehicle.setDriver(nullptr, nullptr);
    std::cout << "  ScriptManager::setState moves the last used car on the loaded session\n";
}

// ---------------------------------------------------------------- OG-355: the skip button and the sniper / camera aim
std::array<short, 2> centreOf(const std::array<float, 4> &region) {
    return {static_cast<short>((region[0] + region[2]) / 2), static_cast<short>((region[1] + region[3]) / 2)};
}
void raiseButton(RetailWorldSession &session, std::int32_t action, std::int32_t type) {
    session.host().events().raise(RetailVirtualButtonEvent(action, type));
}

// ScriptManager::skipCutscene 0x33d3f1 from a touch on the skip button: ScriptManager::update's VirtualButton::update
// 0x32c475, EvVButton(Released, 18), COnFootControlHandler::onEvent 0x32ed9a.
void skipCutscene(Application &app, RetailWorldSession &session) {
    auto &host = session.scriptManagerHost();
    auto &vm = session.host().scripts()->vm();
    const auto &skipped = session.host().scripts()->worldFields().cutsceneSkipped;
    const auto cursor = [&] { return static_cast<std::int32_t>(vm.manager().commandCursor); };
    const auto tap = [&] {
        const auto at = centreOf(host.skipButton().touchRegion);
        app.touch.touchBegan({at[0], at[1]}, 7);
        host.updateSkipButton();
        app.touch.touchEnded({at[0], at[1]}, 7);
        host.updateSkipButton();
        host.updateSkipButton();
    };
    // setState 3 / 6 run inside ScriptManager::update, whose VM the session binds to its script host.
    struct Rebind {
        RetailScriptVm &vm;
        RetailScriptHost *previous;
        ~Rebind() { vm.bind(previous); }
    } rebind{vm, vm.boundHost()};
    vm.bind(&session.scriptHost());
    session.host().setCinematicState(0);
    host.setManagerState(0);
    const auto before = cursor();
    // 0x33d402: outside a cinematic nothing happens.
    session.controlsUi().skipCutscene();
    require(!skipped && cursor() == before, "0x33d406: no skip outside a cinematic");
    for (const std::int32_t shown : {1, 4}) {
        host.setManagerState(shown);
        require(host.skipButton().isVisible() && session.host().controlManager().isLocked(),
                "setState 1 / 4 shows the skip button and locks the controls");
        missionState(session, 3); // Mission::update(0): state 3 ends at once, blocking commands skipped (0x33d41e)
        tap();
        require(!host.skipButton().isVisible(), "0x33d40c: hideSkipButton");
        require(cursor() == before + 1, "0x33d412: skipBlockingCommands counts +0x14 up once");
        require(skipped, "0x33d418: +0x4d = 1");
        require(session.host().mission()->getState() == 4, "0x33d41e: Mission::update(0)");
        // A second press: the hidden button raises nothing, and a second call stops at +0x4d.
        tap();
        session.controlsUi().skipCutscene();
        require(cursor() == before + 1 && skipped, "0x33d3fa: the second skip of a cinematic does nothing");
        missionState(session, 0);
        // setState 3 / 6: resumeBlockingCommands and +0x4d = 0.
        host.setManagerState(shown + 2);
        require(cursor() == before && !skipped && !app.inCutscene, "setState 3 / 6 takes the skip back");
        host.setManagerState(0);
        require(!session.host().controlManager().isLocked(), "setState 0 unlocks the controls");
    }
    // CDrivingControlHandler::onEvent 0x32db3e reaches the same call; so does state 6's last frame.
    session.host().setCinematicState(6);
    session.controlHost().skipCutscene();
    require(skipped && cursor() == before + 1, "isInCinematic 0x33d04d covers state 6");
    session.host().setCinematicState(0);
    vm.resumeBlockingCommands();
    session.host().scripts()->worldFields().cutsceneSkipped = false;
    std::cout << "  ScriptManager::skipCutscene runs on the loaded session\n";
}

// CControlManager::enterSniping 0x32d299 / exitSniping 0x32d45d for the sniper rifle (8) and the camera (9).
void sniping(Application &app, RetailWorldSession &session) {
    using Hud = RetailHud::ActiveHud;
    auto &controls = session.host().controlManager();
    auto &player = *session.player();
    auto &weapons = *session.weaponManager();
    session.host().setCinematicState(0);
    missionState(session, 0);
    session.scriptManagerHost().setTutorialsEnabled(true);
    app.hud.minimap(); // the HUD exists
    session.hud().show();
    RetailControlManager::sniperTutorialShown = RetailControlManager::cameraTutorialShown = false;
    auto &cameraHost = session.host().playerCameraHost();
    // EventManager::raise 0x35494d applies the pending handler attaches / detaches first (a player re-enters the
    // sight through a raised event); CameraManager::update 0x332771 runs FPSCamera::enter once the 0.3 s
    // transition is over.
    const auto transition = [&] {
        session.host().events().refresh();
        for (int i = 0; i < 15; ++i)
            app.camera.update(cameraHost, 33.f);
    };
    const auto graph = [&] { player.sceneNode()->root().updateAbsolutePosition(true); };
    for (const std::int32_t type : {8, 9}) {
        const std::string name = type == 8 ? "sniper" : "camera";
        weapons.unlockWeapon(type);
        weapons.setAmmo(weapons.getWeaponInList(type)->ammoType(), 20);
        session.playerWeaponHost().hudSwitchWeapon(type);
        session.playerWeaponHost().characterSwitchWeapon();
        require(weapons.getCurrentWeapon()->weaponType() == type, "the " + name + " is the current weapon");
        app.hosts.menuHost.stack.clear();
        // COnFootControlHandler::handleAttackPressed's path for weapon types 8 / 9 is retail_controls' own test.
        controls.lock();
        controls.enterSniping(true);
        const auto shown = type == 8 ? Hud::sniper : Hud::camera;
        // enterSniping's own call (0x32d2ae); FPSCamera::enter makes a second one after the transition.
        require(app.hud.activeHud() == shown, "0x32d2ae: enterSniping swaps to the " + name + " IHud at once");
        transition();
        require(app.hud.activeHud() == shown && app.hud.isVisible(), "0x323abd: the " + name + " IHud is active and shown");
        require(app.hud.componentVisible(hudButton120) && app.hud.componentVisible(hudButton124) &&
                    app.hud.componentVisible(hudSniperSight) == (type == 8) &&
                    app.hud.componentVisible(hudBackground) == (type == 9),
                "the " + name + "'s sight and buttons");
        require(controls.active() == RetailControlHandlerKind::sniper && !controls.isLocked(),
                "the sniper handler is active and FPSCamera::enter unlocked the controls");
        require(app.camera.mode == 4 && app.camera.fps.entered, "CameraManager::enterMode(4)");
        require((player.flags240() & 0x800u) && !player.sceneNode()->root().visible(), "FPSCamera::enter hides the Player");
        std::int32_t text = 0, title = 0;
        app.menu.getTutorialIds(text, title);
        require(text == (type == 8 ? 12422 : 12424) && title == 12423 &&
                    app.hosts.menuHost.stack == std::vector<std::string>{"Tutorial"},
                "0x32d314: the " + name + " tutorial");
        app.hosts.menuHost.stack.clear();
        // FPSCamera::scroll 0x333e41: a drag to the right turns the Player to the right (OG-659's sense).
        graph();
        const auto before = player.getFront();
        app.menu.consumedCursorCount = 0;
        app.touch.touchBegan({200, 160}, 3);
        app.camera.fps.update(cameraHost, app.camera.node, 0.033f);
        app.touch.touchMoved({260, 160}, 3);
        app.camera.fps.update(cameraHost, app.camera.node, 0.033f);
        app.touch.touchEnded({260, 160}, 3);
        app.camera.fps.update(cameraHost, app.camera.node, 0.033f);
        graph();
        const auto after = player.getFront();
        require(after[0] * before[1] - after[1] * before[0] > 0.1f, "a drag to the right turns the " + name + " right");
        // SniperControlHandler::handleAttackPressed 0x32f159: PlayerTest::attack 0x305a1d, snipe / photo.
        app.clock.now += 5000;
        const auto clip = weapons.getCurrentWeapon()->clip();
        app.hud.message().clearMessage(true);
        player.photoTargets.clear();
        player.photoTargets.push_back(&player); // a target that is never in front of the lens
        const auto photo = [&] { return static_cast<const RetailHudBackground *>(app.hud.component(hudBackground))->photoTaken; };
        raiseButton(session, RetailVirtualButtonEvent::pressed, RetailButtonType::attack);
        if (type == 8) {
            require(weapons.getCurrentWeapon()->clip() == clip - 1 && !photo(), "PlayerTest::snipe 0x30577d fires one round");
        } else {
            require(photo() && weapons.getCurrentWeapon()->clip() == clip, "Weapon::photo 0x330ecd closes the shutter");
            require(app.hud.message().textId == 0x3057, "PlayerTest::photo 0x3032ac: the missed photo's message");
        }
        player.photoTargets.clear();
        raiseButton(session, RetailVirtualButtonEvent::released, RetailButtonType::attack);
        const auto left = [&](const std::string &how) {
            require(app.hud.activeHud() == Hud::walking && app.hud.isVisible() && !app.hud.componentVisible(hudButton120) &&
                        !app.hud.componentVisible(hudSniperSight) && !app.hud.componentVisible(hudBackground),
                    how + ": the walking HUD is back");
            require(controls.active() == RetailControlHandlerKind::onFoot && !controls.isLocked(), how + ": on foot, unlocked");
            require(!app.camera.fps.entered && app.camera.mode == 0 && app.camera.fov() == 49, how + ": the follow camera");
            require(!(player.flags240() & 0x800u) && player.sceneNode()->root().visible(), how + ": the Player is shown");
        };
        // The exit button (type 10), then damage: PlayerTest::applyDamage 0x30142d calls exitSniping first.
        app.camera.fps.zoom(app.camera.node, 20);
        raiseButton(session, RetailVirtualButtonEvent::released, RetailButtonType::exitSight);
        left("the " + name + "'s exit button");
        session.host().events().refresh();
        controls.enterSniping(true);
        transition();
        require(app.hud.activeHud() == shown && app.hosts.menuHost.stack.empty(), "the " + name + " again, without its tutorial");
        const auto health = player.getHealth();
        player.applyDamage(1, nullptr, true);
        require(player.getHealth() == health - 1, "the damage counts");
        left("damage at the " + name);
        session.host().events().refresh();
        // A cinematic hides the sight and gives it back: setState 1 / 0 only hide and show the active IHud, and the
        // locked sniper handler ignores the skip button (SniperControlHandler::onEvent 0x32f39a).
        controls.enterSniping(true);
        transition();
        session.scriptManagerHost().setManagerState(1);
        require(!app.hud.isVisible() && !app.hud.componentVisible(hudButton120), "a cinematic hides the " + name);
        raiseButton(session, RetailVirtualButtonEvent::released, RetailButtonType::skip);
        require(!session.host().scripts()->worldFields().cutsceneSkipped, "0x32f39a: no skip from the locked sniper handler");
        session.scriptManagerHost().setManagerState(3);
        session.scriptManagerHost().setManagerState(0);
        require(app.hud.activeHud() == shown && app.hud.isVisible(), "the " + name + " is back after the cinematic");
        raiseButton(session, RetailVirtualButtonEvent::released, RetailButtonType::exitSight);
        left("the " + name + " after a cinematic");
        session.host().events().refresh();
    }
    std::cout << "  the sniper and camera aim, fire and leave on the loaded session\n";
}

// CDrivingControlHandler's attack: Vehicle::shoot 0x310909 on the Player's car, and PlayerTest::attack 0x305a1d on foot
// with a gun, through the session's control host.
void gunAttacks(Application &app, RetailWorldSession &session) {
    auto &player = *session.player();
    auto &weapons = *session.weaponManager();
    auto &host = session.controlHost();
    session.host().setCinematicState(0);
    weapons.unlockWeapon(5);
    weapons.setAmmo(weapons.getWeaponInList(5)->ammoType(), 60);
    session.playerWeaponHost().hudSwitchWeapon(5);
    session.playerWeaponHost().characterSwitchWeapon();
    auto &gun = *weapons.getCurrentWeapon();
    require(gun.weaponType() == 5, "the submachine gun is the current weapon");
    app.clock.now += 5000;
    // The round leaves at the clip's frame (Character::update); the press starts the shooting clip.
    player.goToIdle();
    const auto idle = player.currentAnimationId();
    host.attack(true);
    require(idle != 52 && player.currentAnimationId() == 52, "PlayerTest::attack 0x305a1d starts the shooting clip");
    // A held button (first = false) from the idle readies the gun first (0x305a64).
    player.goToIdle();
    player.movementState().movementFlags &= ~0x04000000u;
    host.attack(false);
    require(player.currentAnimationId() == 140, "0x305ac2: the held button readies the gun before it shoots");
    player.goToIdle();
    require(static_cast<bool>(player.lastUsedVehicle), "the rented car");
    auto &vehicle = dynamic_cast<RetailVehicle &>(player.objectWords().require(player.lastUsedVehicle, "test"));
    player.setVehicleWord(player.lastUsedVehicle);
    vehicle.setDriver(&player, nullptr);
    app.clock.now += 5000;
    const auto clip = gun.clip();
    host.vehicleShoot(host.playerVehicle());
    vehicle.setDriver(nullptr, nullptr);
    player.setVehicleWord({});
    require(gun.clip() < clip, "Vehicle::shoot 0x310909 fires the driver's gun");
    std::cout << "  the on-foot and drive-by attacks fire on the loaded session\n";
}

// OG-685: script 36's MissionProtectNPC(Juan_00) with Juan_00 far from the Player, so without a scene.
// MissionConditionProtectNPC::evaluate 0x337931 calls isDead (vt+0x54) only; StayWithin 0x33820d calls GetPosition.
// OG-685 review: a seated NPC without a scene is asked for its position all the same and answers with its Vehicle's (NPC::
// GetPosition 0x2fd70d: +0xec bit 10 set and +4 bit 1 clear).
void missionTargetWithoutScene(Application &app, RetailWorldSession &session) {
    RetailNpc *npc = nullptr;
    RetailVehicle *car = nullptr;
    for (int list = 0; list < 3; ++list)
        for (auto *entry = session.loader().manager()->lists().first(list); entry; entry = entry->next())
            if (auto *object = dynamic_cast<RetailNpc *>(entry); !npc && object && object->name() && *object->name() &&
                                                                !object->sceneNode() && !object->isDead() &&
                                                                !object->hasVehicleField())
                npc = object;
            else if (auto *vehicle = dynamic_cast<RetailVehicle *>(entry); !car && vehicle && vehicle->sceneNode())
                car = vehicle;
    require(npc && car, "a living named NPC without a scene and a car with one");
    const std::string name = npc->name();
    const RetailMissionTargetLookup lookup = [&](std::string_view target) { return session.missionTargets().target(target); };
    const auto evaluate = [&](CityMissionConditionType type, const std::string &target) {
        RetailMissionConditions conditions;
        CityMissionConditionCommand command;
        command.type = type;
        command.target = target;
        command.argument = 1000;
        conditions.add(command);
        RetailMissionConditionUpdate shown;
        return conditions.evaluate(0, 33, false, {0, 0, 0}, lookup, shown);
    };
    require(evaluate(CityMissionConditionType::protectNpc, name), "ProtectNPC passes for " + name + " without a scene");
    std::string error;
    try {
        (void)evaluate(CityMissionConditionType::stayWithin, name);
    } catch (const std::exception &e) {
        error = e.what();
    }
    require(error.find("0x33820d") != std::string::npos && error.find(name) != std::string::npos,
            "StayWithin reports the target without a scene, not a made-up position: " + error);
    // MissionConditionStayBetween::evaluate 0x337db9 fails for a removed target (+0x14) before it reads any position.
    RetailMissionConditions spying;
    spying.bindSpyGauge(&app.hud);
    CityMissionConditionCommand spy;
    spy.type = CityMissionConditionType::stayBetween;
    spy.target = name;
    spy.argument = 2000;
    spy.minimumDistanceCm = 200;
    spying.add(spy);
    spying.targetRemoved(name);
    RetailMissionConditionUpdate spied;
    require(!spying.evaluate(0, 33, false, {0, 0, 0}, lookup, spied), "StayBetween fails for a removed target");
    // OG-694: the session's Mission condition list on the session's EventManager: MissionConditionStayBetween is attached to
    // event 16 for its lifetime, and onEvent 0x337d5c marks only the EvNPC 9 (NPC::notifyAttacked) of its own target.
    {
        auto &conditions = session.missionHost().conditions();
        auto &events = session.host().events();
        require(conditions.size() == 0, "OG-694: no mission condition before the check");
        RetailNpc *other = nullptr;
        for (std::int32_t list = 0; list < 3 && !other; ++list)
            for (auto *e = session.loader().manager()->lists().first(list); e && !other; e = e->next())
                if (auto *candidate = dynamic_cast<RetailNpc *>(e); candidate && candidate != npc)
                    other = candidate;
        require(other != nullptr, "OG-694: a second NPC");
        const auto attached = [&] {
            events.refresh();
            for (std::int32_t group = 0; group < events.groupCount(); ++group)
                if (events.groupEventId(group) == 16)
                    return events.receivers(group).size();
            return std::size_t(0);
        };
        const auto before = attached();
        const auto from = session.player()->getPosition();
        const RetailMissionTargetLookup inRange = [&](std::string_view) {
            return RetailMissionTargetState{{from[0] + 1000.f, from[1], from[2]}};
        };
        const auto passes = [&] {
            RetailMissionConditionUpdate shown;
            return conditions.evaluate(0, 33, false, from, inRange, shown);
        };
        require(conditions.add(spy), "OG-694: the StayBetween is registered");
        require(attached() == before + 1, "OG-694: the StayBetween is attached to event 16");
        require(passes(), "OG-694: an untouched target in range passes");
        events.raise(RetailAiEvent(16, 9, other));
        require(passes(), "OG-694: the attack on another NPC is not the target's");
        for (const std::int32_t state : {5, 8, 14, 21, 22})
            events.raise(RetailAiEvent(16, state, npc));
        events.raise(RetailAiEvent(22, 9, npc));
        require(passes(), "OG-694: only EvNPC 9 marks the condition");
        session.npcHost().raiseNpcEvent(9, *npc); // NPC::notifyAttacked 0x2fed74
        require(!passes(), "OG-694: the attacked target fails the condition");
        conditions.clear();
        require(attached() == before, "OG-694: the destroyed StayBetween is detached");
        require(conditions.add(spy) && passes(), "OG-694: a new condition on the attacked target starts unmarked");
        // The Mission is failed while the event is dispatched: the receiver outlives the dispatch it is detached in.
        struct Clearing final : RetailEventReceiver {
            RetailMissionConditions &list;
            explicit Clearing(RetailMissionConditions &value) : list(value) {}
            void onEvent(const RetailEvent &, RetailEventManager &) override { list.clear(); }
        } clearing(conditions);
        conditions.clear();
        events.refresh();
        events.attach(16, &clearing);
        require(conditions.add(spy), "OG-694: a StayBetween behind the clearing receiver");
        events.raise(RetailAiEvent(16, 9, npc));
        require(conditions.size() == 0, "OG-694: cleared inside the dispatch");
        events.detach(16, &clearing);
        require(attached() == before, "OG-694: nothing stays attached");
    }
    require(!(npc->flags() & 2) && !(npc->flags240() & 0x400), "the NPC without a scene is on foot");
    auto &words = session.player()->objectWords();
    npc->setVehicle(session.playerFrame()->vehicleObject(words.word(*car)));
    npc->movementState().movementFlags |= 0x400;
    const auto seated = session.missionTargets().target(name);
    const auto at = car->getPosition();
    require(seated && seated->getPosition && seated->getPosition() == std::array<float, 3>{at[0], at[1], at[2]},
            "a seated NPC without a scene stands where its Vehicle does");
    evaluate(CityMissionConditionType::stayWithin, name); // no stop
    npc->movementState().movementFlags &= ~0x400u;
    npc->setVehicle(nullptr);
    // A Transformation has no scene either and keeps its own position (0x30783d).
    const auto placed = session.missionTargets().target("Checkpoint_C3M2_01");
    require(placed && !placed->getPosition && std::hypot(placed->position[0], placed->position[1]) > 1000.0f,
            "Checkpoint_C3M2_01 keeps its position");
    std::cout << "  a protected NPC without a scene passes its condition on the loaded session\n";
}

// OG-685: WeaponManager::setWeapon 0x331821 empties the hand (removeAll 0x273b4d) and hangs the current gun under it. The
// guns taken out keep their LevelObject +16 scene without a parent and go back into the hand: every ordered weapon pair.
void weaponReequip(Application &, RetailWorldSession &session) {
    auto &player = *session.player();
    auto &weapons = *session.weaponManager();
    session.host().setCinematicState(0);
    const auto hand = [&](const char *uid) -> RetailActorSceneNode & {
        auto *node = player.sceneNode()->root().findUid(uid);
        require(node, std::string("the Player's ") + uid);
        return *node;
    };
    const auto sceneRoot = [](RetailWeaponNode scene) { return &static_cast<RetailActorScene *>(scene)->root(); };
    const auto equip = [&](std::int32_t type, const std::string &after) {
        const auto what = "weapon " + std::to_string(type) + " after " + after;
        session.playerWeaponHost().hudSwitchWeapon(type);
        session.playerWeaponHost().characterSwitchWeapon();
        auto &weapon = *weapons.getCurrentWeapon();
        require(weapon.weaponType() == type, what + " is the current weapon");
        const auto &right = hand("r_h_weapon-node").children();
        const auto &left = hand("l_h_weapon-node").children();
        if (type == 0) {
            require(right.empty() && left.empty(), what + ": empty hands");
            return;
        }
        auto *gun = sceneRoot(weapon.self().sceneNode());
        require(right == std::vector<RetailActorSceneNode *>{gun} && gun->visible(), what + ": that gun alone in the right hand");
        require(weapon.isDouble() ? left == std::vector<RetailActorSceneNode *>{sceneRoot(weapon.nodes().second)} : left.empty(),
                what + ": the left hand holds the second gun of a double weapon only");
        gun->updateAbsolutePosition(true);
        const auto at = gun->absolute(), holder = hand("r_h_weapon-node").absolute();
        require(std::hypot(at[12] - holder[12], at[13] - holder[13], at[14] - holder[14]) < 60.0f, what + ": the gun is at the hand");
    };
    for (std::int32_t first = 0; first < 10; ++first)
        for (std::int32_t second = 0; second < 10; ++second) {
            equip(first, "the previous pair");
            equip(second, std::to_string(first));
            equip(first, std::to_string(first) + ", " + std::to_string(second));
        }
    // The Weapon is what holds a gun out of the hand: a constructScene reference and no edge.
    equip(1, "all pairs");
    auto *beretta = weapons.getCurrentWeapon();
    equip(0, "the beretta");
    require(!sceneRoot(beretta->self().sceneNode())->parent() &&
                beretta->self().levelObject()->constructedScene().use_count() == 1 &&
                session.weaponHost().liveNode(beretta->self().sceneNode()) == sceneRoot(beretta->self().sceneNode()),
            "the beretta out of the hand has no parent, its Weapon alone holds it, and the host still finds it");
    // The same after ISceneNode::remove 0x2728fd, and the host takes no reference of its own (from OG-681's follow-up).
    auto &host = session.weaponHost();
    const auto gun = beretta->self().sceneNode();
    auto *holder = host.sceneNodeFromUid(player.sceneNode(), "r_h_weapon-node");
    host.setVisible(gun, true);
    host.addChild(holder, gun);
    require(sceneRoot(gun)->parent() == &hand("r_h_weapon-node"), "addChild takes the beretta back into the hand");
    host.remove(gun);
    require(!sceneRoot(gun)->parent() && host.liveNode(gun) == sceneRoot(gun) && host.heldReferences(gun) == 0 &&
                beretta->self().levelObject()->constructedScene().use_count() == 1,
            "the beretta removed from the hand is still found, and the host holds no reference");
    std::cout << "  every weapon pair goes into and out of the hand on the loaded session\n";
}

// PlayerTest::attack 0x305a1d with Fists: Character::punch 0x2f710d takes its clips from s_fistsCombatSequence, which the
// Player's bindAnimation 0x2f23fd filled (0x2f2542..0x2f2560).
void fists(Application &app, RetailWorldSession &session) {
    auto &player = *session.player();
    session.host().setCinematicState(0);
    require(session.combatGlobals().fistsCombatSequence == std::array<std::int32_t, 7>{144, 94, 92, 93, 95, 90, 91},
            "Character::s_fistsCombatSequence after the Player's bind");
    session.playerWeaponHost().hudSwitchWeapon(0);
    session.playerWeaponHost().characterSwitchWeapon();
    require(session.weaponManager()->getCurrentWeapon()->weaponType() == 0, "Fists are the current weapon");
    player.goToIdle();
    app.clock.now += 5000;
    session.controlHost().attack(true);
    require(player.currentAnimationId() == 144, "the first punch from the idle is clip 144");
    std::cout << "  the punch takes its clip on the loaded session\n";
}

// The application ScriptManager's part in GSFailure: paused and resumed, and a mission failure (s_failure 0) that
// respawns nobody.
struct FailureInstance final : RetailWorldScriptManagerInstance {
    explicit FailureInstance(const RetailSprite &sprite) : sprite(sprite) {}
    const RetailSprite &sprite;
    bool paused = false;
    void pause() override { paused = true; }
    void resume() override { paused = false; }
    std::int32_t failureCause() override { return 0; }
    void respawnFromBustedOrDie(bool) override { throw std::logic_error("a mission failure respawned the Player"); }
    const RetailSprite &cinematicsHudSprite() override { return sprite; }
};

// GSFailure::update 0x2e20dd, the press that retries: Script::setState(2, -1) 0x33922d (0x2e22ce) outside
// ScriptManager::update.
void failureRetry(Application &app, RetailWorldSession &session) {
    auto &vm = session.host().scripts()->vm();
    session.host().setCinematicState(0);
    app.hosts.menuHost.stack.clear();
    app.failure = {};
    app.failure.die = app.failure.busted = true; // the mission failure cutscene, script 92, is left
    static const RetailScriptManagerSprites sprites = loadRetailScriptManagerSprites(app.files, 480);
    static FailureInstance instance(sprites.cinematicsHud); // outlives the session, whose teardown resumes it
    session.bindScriptManager(&instance);
    session.missionFlowStates().pushFailure();
    auto *failure = session.failureState();
    require(failure && instance.paused && vm.state(92) != RetailScriptVm::State::running, "pushState<GSFailure>");
    for (int i = 0; i < 40 && failure->timer() > 0; ++i)
        failure->update(&app.stateMachine);
    const auto *previous = vm.boundHost();
    app.touch.touchBegan({240, 160}, 7);
    failure->update(&app.stateMachine);
    app.touch.touchEnded({240, 160}, 7);
    for (int i = 0; i < 3 && session.failureState(); ++i)
        failure->update(&app.stateMachine);
    require(!session.failureState() && !instance.paused && app.failure.missionFailed, "the press ends GSFailure");
    require(vm.state(92) == RetailScriptVm::State::running && vm.boundHost() == previous,
            "Script::setState 0x33922d runs script 92 and leaves the VM's host as it was");
    std::cout << "  the failure screen's press starts its cutscene on the loaded session\n";
}

// OG-692: the "Jump To" page, ScriptManager::resetGame 0x33ed95 while a script holds a weapon limit and a cinematic.
void menuResetGame(Application &app, RetailWorldSession &session) {
    auto &vm = session.host().scripts()->vm();
    auto &weapons = *session.weaponManager();
    auto *const previous = vm.boundHost();
    for (const std::int32_t script : {94, 32}) {
        // The first story script takes both within its first commands, once its mission runs (MissionStart 0x33a89a).
        retailWorldMenuResetGame(session, false, 17);
        missionState(session, 4);
        session.host().setCinematicState(0);
        vm.bind(&session.scriptHost());
        for (int i = 0; i < 100 && (weapons.getWeaponLimitedTo(-1) == -1 || !session.host().cinematicState()); ++i) {
            app.clock.now += 33;
            vm.executeRunningScripts(33);
            if (session.host().cinematicState() == 1) // ScriptManager::update ends the bars' slide
                session.scriptManagerHost().setManagerState(2);
        }
        vm.bind(previous);
        require(weapons.getWeaponLimitedTo(-1) != -1 && session.host().cinematicState() != 0,
                "script 17 holds a weapon limit and a cinematic (at command " + std::to_string(vm.commandIndex(17)) + ")");
        retailWorldMenuResetGame(session, false, script);
        require(vm.state(script) == RetailScriptVm::State::running && vm.state(17) == RetailScriptVm::State::locked,
                "resetGame runs the chapter's script alone");
        require(session.host().mission()->getState() == 0, "ScriptManager::missionIdle 0x33d2e1 ends the mission");
        require(weapons.getWeaponLimitedTo(-1) == -1, "Script::rewind 0x3399f1 ends the weapon limit");
        require(session.host().cinematicState() == 3, "Script::rewind 0x3399f1 ends the cinematic: ScriptManager::setState(3)");
        require(vm.boundHost() == previous, "the VM's host is as it was");
    }
    require(vm.state(94) != RetailScriptVm::State::running, "the first chapter's script no longer runs");
    // Script 17's rewind restores the level that the script stored; script 32 stored none, so this is resetGame's own 0.
    session.scriptHost().setWantedLevel(2);
    retailWorldMenuResetGame(session, false, 94);
    require(session.host().wantedInstance().level == 0, "resetGame sets the wanted level to 0 (0x33ee36)");
    std::cout << "  the menu's resetGame gives back the limit and the cinematic on the loaded session\n";
}

// OG-702: PlayerTest::switchContext 0x301a75 with every set of scripts that can wait when the story enters and leaves
// the prison (SCRIPT_VM.md "Contexts and freeze"), read from the retail scripts: the story's way from the first script to
// 46 unlocks (opcode 3) two more chains of optional races, and each chain waits in one of its scripts or is over.
void prisonSwitches(Application &app, RetailWorldSession &session) {
    using State = RetailScriptVm::State;
    auto &vm = session.host().scripts()->vm();
    auto &h = session.scriptHost();
    auto &player = *session.player();
    const auto *const previous = vm.boundHost();
    require(vm.owner() == &h && !previous, "the session's Script VM belongs to the K33 facade");
    const auto lock = [&] { retailWorldMenuResetGame(session, true, static_cast<std::int32_t>(vm.scriptCount())); };
    const auto run = [&](std::uint32_t id) { vm.setState(id, State::running, RetailScriptVm::anyContext); };
    const auto update = [&] {
        app.clock.now += 33;
        vm.executeRunningScripts(33);
    };
    const auto runUntil = [&](std::int32_t context, const std::string &what) {
        for (int i = 0; i < 200 && player.context() != context; ++i)
            update();
        require(player.context() == context, what);
    };
    const auto checkpoint = [&](std::uint32_t id) { return vm.findObject(vm.peekCommand(id, 0)->text(1)); };
    const auto shown = [&](std::uint32_t id) {
        const auto object = checkpoint(id);
        require(object != 0, "script " + std::to_string(id) + "'s checkpoint is in the city");
        return h.isEnabled(object) && (h.objectFlags(object) & 0x20u);
    };
    const auto hidden = [&](std::uint32_t id) {
        const auto object = checkpoint(id);
        return !h.isEnabled(object) && !(h.objectFlags(object) & 0x20u);
    };
    const auto set = [](const std::vector<std::uint32_t> &races) {
        std::string text = "{";
        for (const auto id : races)
            text += ' ' + std::to_string(id);
        return text + " }: ";
    };
    const auto wait = [&](const std::vector<std::uint32_t> &races, const std::string &what) {
        for (const auto id : races)
            require(vm.state(id) == State::running && vm.context(id) == 0 && vm.commandIndex(id) == 0 && shown(id),
                    set(races) + "script " + std::to_string(id) + " waits at its checkpoint " + what);
    };
    const auto frozen = [&](const std::vector<std::uint32_t> &races, const std::string &what) {
        for (const auto id : races)
            require(vm.state(id) == State::frozen && vm.context(id) == 0 && hidden(id),
                    set(races) + "script " + std::to_string(id) + " is frozen without its checkpoint " + what);
    };
    if (player.context() != 0)
        player.switchContext(0, false);
    const auto unlocks = [&](std::uint32_t id) {
        std::vector<std::uint32_t> ids;
        for (std::int32_t k = 0; k < vm.commandCount(id); ++k)
            if (const auto *command = vm.peekCommand(id, k - vm.commandIndex(id)); command->opcode == 3)
                ids.push_back(static_cast<std::uint32_t>(command->number(1)));
        return ids;
    };
    std::vector<std::uint32_t> story;
    std::set<std::uint32_t> seen;
    const std::function<bool(std::uint32_t)> reach = [&](std::uint32_t id) {
        if (!seen.insert(id).second)
            return false;
        story.push_back(id);
        if (id == 46)
            return true;
        for (const auto next : unlocks(id))
            if (reach(next))
                return true;
        story.pop_back();
        return false;
    };
    require(reach(94), "the first script leads to script 46");
    std::vector<std::vector<std::int32_t>> chains;
    for (const auto id : story)
        for (auto next : unlocks(id)) {
            if (id == 46 || std::find(story.begin(), story.end(), next) != story.end())
                continue;
            auto &chain = chains.emplace_back(1, -1); // -1: the chain is over
            for (;;) {
                require(vm.peekCommand(next, 0)->opcode == 64, "an optional script waits at a checkpoint first");
                chain.push_back(static_cast<std::int32_t>(next));
                const auto then = unlocks(next);
                if (then.empty())
                    break;
                require(then.size() == 1, "an optional script unlocks one more");
                next = then.front();
            }
        }
    require(chains == std::vector<std::vector<std::int32_t>>{{-1, 21, 22, 23, 24}, {-1, 43, 34, 35, 77, 68, 69}},
            "two chains of optional races wait beside the story at the prison's door");
    // The scripts that switch the context (opcodes 109 and 110).
    std::vector<std::uint32_t> switches;
    for (std::uint32_t id = 0; id < vm.scriptCount(); ++id)
        for (std::int32_t k = 0; k < vm.commandCount(id); ++k)
            if (const auto opcode = vm.peekCommand(id, k - vm.commandIndex(id))->opcode; opcode == 109 || opcode == 110) {
                switches.push_back(id);
                break;
            }
    require(switches == std::vector<std::uint32_t>{46, 47, 48, 49, 50, 51}, "scripts 46 to 51 switch the context");
    std::size_t sets = 0;
    for (const auto first : chains[0])
        for (const auto second : chains[1]) {
            ++sets;
            std::vector<std::uint32_t> races;
            for (const auto id : {first, second})
                if (id >= 0)
                    races.push_back(static_cast<std::uint32_t>(id));
            lock();
            missionState(session, 0);
            for (const auto id : races)
                run(id);
            update();
            wait(races, "in the city");
            // Script 46 enters the prison itself: SwitchContext (opcode 110) at its command 2.
            run(46);
            runUntil(1, set(races) + "script 46 enters the prison");
            require(vm.state(46) == State::running && vm.context(46) == 1, "script 46 goes on in the prison");
            frozen(races, "in the prison");
            update();
            frozen(races, "after an update in the prison");
            // The pause menu's quit (Menus::Map::Update 0x2ebbc8) from the prison's checkpoint, outside the update.
            vm.setState(46, State::locked, RetailScriptVm::anyContext);
            run(48);
            for (int i = 0; i < 20 && vm.commandIndex(48) < 1; ++i)
                update();
            require(vm.commandIndex(48) == 1 && !hidden(48), "script 48 waits at the prison's first checkpoint");
            player.switchContext(0, false);
            require(vm.state(48) == State::frozen && vm.context(48) == 1 && hidden(48),
                    set(races) + "the prison's script is frozen without its checkpoint in the city");
            update();
            wait(races, "after the quit's switch");
            player.switchContext(1, false);
            frozen(races, "after the Continue's switch");
            require(vm.state(48) == State::running, "the prison's script runs again");
            vm.setState(48, State::locked, RetailScriptVm::anyContext);
            // Script 47 leaves it: SwitchContext (opcode 109) at its command 0.
            run(47);
            runUntil(0, set(races) + "script 47 leaves the prison");
            vm.setState(47, State::locked, RetailScriptVm::anyContext);
            update();
            wait(races, "after the prison");
        }
    require(sets == 35, "every set of waiting races");
    // Between its checkpoint and MissionStart a race runs StopObject and FadeOut beside the story script: the switch
    // freezes it there, with no checkpoint to release, and the way back goes on at the same command.
    for (const std::uint32_t id : {43u, 34u, 35u})
        for (const std::int32_t opcode : {99, 42, 65}) {
            lock();
            missionState(session, 4);
            run(id);
            require(vm.nextCommand(id, opcode), "the race passes its checkpoint");
            const auto at = vm.commandIndex(id);
            missionState(session, 0);
            h.playerSwitchContext(1, false);
            require(vm.state(id) == State::frozen && vm.commandIndex(id) == at, "the started race is frozen");
            h.playerSwitchContext(0, false);
            require(vm.state(id) == State::running && vm.commandIndex(id) == at, "the started race goes on");
        }
    lock();
    missionState(session, 0);
    require(vm.boundHost() == previous && player.context() == 0, "the VM's host and the city are as they were");
    std::cout << "  " << sets << " sets of waiting scripts enter and leave the prison on the loaded session\n";
}

// ScriptManager::rewindRunningScripts 0x33ec05 of a GSFailure retry, and SaveGame::LoadAndApply's resetGame 0x33ed95,
// both outside ScriptManager::update, with a script that waits at a checkpoint (OG-702).
void waitingScriptRewound(Application &app, RetailWorldSession &session) {
    using State = RetailScriptVm::State;
    auto &vm = session.host().scripts()->vm();
    auto &h = session.scriptHost();
    const auto waiting = [&] {
        retailWorldMenuResetGame(session, true, 43);
        app.clock.now += 33;
        vm.executeRunningScripts(33);
        const auto object = vm.findObject(vm.peekCommand(43, 0)->text(1));
        require(vm.state(43) == State::running && h.isEnabled(object), "script 43 waits at its checkpoint");
        return object;
    };
    auto object = waiting();
    RetailWorldMissionFlowSessionBinding([&]() -> RetailWorldSession & { return session; }).rewindRunningScripts();
    require(vm.state(43) == State::running && !h.isEnabled(object) && !(h.objectFlags(object) & 0x20u),
            "the retry's rewind takes the checkpoint away and restarts the script");
    object = waiting();
    session.host().resetGame(true, -1);
    require(vm.state(43) == State::locked && !h.isEnabled(object) && !(h.objectFlags(object) & 0x20u),
            "the save's reset takes the checkpoint away");
    std::cout << "  a waiting script is rewound outside the update on the loaded session\n";
}

// OG-692: Vehicle::disable 0x310fa9 and OnDespawn 0x310e75 of the rented car (GSFailure's despawn after a death or an
// arrest) end its MiniMap tracking.
void rentEnds(Application &, RetailWorldSession &session) {
    auto &player = *session.player();
    session.host().setCinematicState(0);
    for (const bool despawn : {false, true}) {
        retailWorldMenuRentVehicle(session, 36);
        auto &vehicle = dynamic_cast<RetailVehicle &>(player.objectWords().require(player.lastUsedVehicle, "test"));
        require((vehicle.flags() & 0x20u) != 0, "the rented car is tracked by the MiniMap");
        if (despawn)
            vehicle.onDespawn();
        else
            vehicle.disable();
        require((vehicle.flags() & 0x20u) == 0, "a rented car that is gone is not tracked by the MiniMap");
    }
    std::cout << "  a rented car leaves the MiniMap with its scene on the loaded session\n";
}

void run(const std::filesystem::path &directory) {
    // As tests/retail_script_manager_draw.cpp: the session goes first, then the application.
    const auto app = std::make_unique<Application>(directory);
    auto owners = app->owners();
    RetailScriptManagerTutorialsWord application; // RetailApplication's ScriptManager words
    owners.scriptManagerTutorials = &application;
    auto session = std::make_unique<RetailWorldSession>(owners);
    app->hosts.bind(*session);
    app->session = session.get();
    load(*app, *session);
    std::string failures;
    for (const auto &[name, test] : {std::pair{"weapon tutorial", &weaponTutorial}, std::pair{"last used car", &lastUsedVehicle},
                                     std::pair{"skip button", &skipCutscene}, std::pair{"sniping", &sniping},
                                     std::pair{"gun attacks", &gunAttacks}, std::pair{"fists", &fists},
                                     std::pair{"weapon re-equip", &weaponReequip},
                                     std::pair{"mission target without a scene", &missionTargetWithoutScene},
                                     std::pair{"failure retry", &failureRetry}})
        try {
            test(*app, *session);
        } catch (const std::exception &e) {
            failures += std::string("\n  ") + name + ": " + e.what();
        }
    for (const auto &[name, test] : {std::pair{"rented car", &rentEnds}, std::pair{"menu reset", &menuResetGame},
                                     std::pair{"prison switches", &prisonSwitches}, // OG-702
                                     std::pair{"waiting script rewound", &waitingScriptRewound}}) // OG-692
        try {
            test(*app, *session);
        } catch (const std::exception &e) {
            failures += std::string("\n  ") + name + ": " + e.what();
        }
    require(failures.empty(), "on a loaded session:" + failures);
    // OG-757: the quit to the main menu (ScriptManager::unload 0x33fcb0) and the next game's session.
    {
        auto &intro = session->scriptManagerHost().introAnimationObject();
        intro.setAnim(2);
        intro.x = 12.0f;
        intro.y = 34.0f;
        intro.frame = 1.0f;
        session->host().scriptManagerInstance().restoreTimers(1234, 4321);
        session->host().scripts()->vm().setBarAnimations({8, 7}); // an open Dialog low on the screen
        session->missionManagerHost().respawnFromBustedOrDie(true);
        const auto revive = session->missionManagerHost().revive()->words();
        session->beginUnload();
        session.reset();
        app->session = nullptr;
        session = std::make_unique<RetailWorldSession>(owners);
        app->hosts.bind(*session);
        app->session = session.get();
        const auto &next = session->scriptManagerHost().introAnimationObject();
        require(next.animation == 2 && next.frame == 1 && next.x == 12.0f && next.y == 34.0f,
                "OG-757: the next game's ScriptManager has the intro AnimObject (+0x28) of the last one");
        const auto &manager = session->host().scriptManagerInstance();
        require(manager.vehicleNameTimer() == 1234, "OG-757: ... the time of the car's name (+0x50)");
        require(manager.achievementTimer() == 4321, "OG-757: ... the time of the achievement widget (+0x68)");
        const auto *bill = session->missionManagerHost().revive();
        require(bill && bill->words().state == revive.state && bill->words().busted && bill->words().penalty == revive.penalty,
                "OG-757: ... the Revive (+0x40)");
        require(session->scriptManagerHost().vehicleNameAnimationObject().animation == -1 && !session->host().mission() &&
                    !session->host().scripts(),
                "OG-757: what unload resets or deletes is not kept");
        require(!application.kept()->revive && application.kept()->vehicleNameTimer == 0 &&
                    application.kept()->achievementTimer == 0,
                "OG-757: the words belong to the new session");
        require(session->host().barAnimations() == std::array{8, 7}, "OG-757: ... the bars' animations (+0x54 / +0x58)");
        session->host().scriptManagerInstance().restoreTimers(0, 0); // this rig has no achievement widget to hide
        session->scriptManagerHost().introAnimationObject().setAnim(-1);
        app->drawAll = false; // Application +0x68, which the loading screen of a new game finds clear
        load(*app, *session);
        require(session->host().scripts()->vm().manager().unknown84 == 8 &&
                    session->host().scripts()->vm().manager().unknown88 == 7,
                "OG-757: loadScript leaves the bars' animations alone");
        std::cout << "  the next session goes on with the ScriptManager words that the quit leaves\n";
    }
    session.reset();
    app->session = nullptr;
}
} // namespace loaded
} // namespace

int main(int argc, char **argv) {
    session_test::installTestCleanup();
    std::cout << std::unitbuf;
    try {
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets")
                assets = argv[i + 1];
        if (assets.empty()) {
            std::cerr << "usage: world_host_script_manager_test --assets <retail data>\n";
            return 2;
        }
        run(assets);
        loaded::run(assets);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_script_manager: " << e.what() << '\n';
        return 1;
    }
}
