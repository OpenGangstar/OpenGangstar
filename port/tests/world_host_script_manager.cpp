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
#include "retail_events.h"
#include "retail_menu.h"
#include "retail_script_vm.h"
#include "retail_sprite.h"
#include "world_host_hud.h"
#include "world_host_mission_flow.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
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
    std::optional<std::int32_t> playerVehicleIndex() override { return vehicle; }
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
    void pushState(const char *) override { unused("pushState"); }
    void switchState(const char *) override { unused("switchState"); }
    void popState() override { unused("popState"); }
    std::string currentStateName() override { unused("currentStateName"); }
    void refreshCurrentState() override { unused("refreshCurrentState"); }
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
    std::optional<std::int32_t> vehicleMetatype() override { throw std::runtime_error("no HUD transition"); }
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
    std::vector<std::string> &log;
    Logged(RetailWorldScriptManagerHost &host, std::vector<std::string> &calls) : h(host), log(calls) {}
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
    void setManagerState(std::int32_t s) override { log.push_back(fmt("setManagerState %d", s)), h.setManagerState(s); }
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
    Logged logged{host, calls};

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
    if (startsWith(row, "setManagerState "))
        return "ScriptManager::setState 0x33f1ed";
    if (row == "enterFailure")
        return "the s_failure block runs in its K31 owner";
    if (row == "showNextAchievement" || row == "hideAchievement")
        return "MenuManager +0x1a4 widgets[10]";
    if (row == "showWeaponTutorial")
        return "MenuManager::setTutorialIds 0x2e3e8d";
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
        // The strict stops throw before any effect.
        const auto before = app.state();
        for (const auto &[name, f] : std::vector<std::pair<const char *, std::function<void()>>>{
                 {"setManagerState 2", [&] { app.host.setManagerState(2); }},
                 {"showNextAchievement", [&] { app.host.showNextAchievement(); }},
                 {"hideAchievement", [&] { app.host.hideAchievement(); }},
                 {"showWeaponTutorial", [&] { app.host.showWeaponTutorial(); }}}) {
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
    std::cout << "world_host_script_manager: " << compared << " rows match the original; " << stops
              << " sections stop at a host method with no native owner (" << unreached << " original rows after them)\n";
}
} // namespace

int main(int argc, char **argv) {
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
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_script_manager: " << e.what() << '\n';
        return 1;
    }
}
