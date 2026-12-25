// OG-217 (cluster K30): RetailWorldMissionHost, the production RetailMissionHost (world_host_mission.h),
// against original execution (tests/world_host_mission_original.inc, port/build/og217/og217_oracle.py).
//
// The oracle runs the original Mission::idle / start / update / end and the K30 callee bodies
// (ScriptManager::checkScreenPress / areBlockingCommandsSkipped, PlayerTest::addCash / clearPhotoTargets,
// Reward::setMessage, AnimObject) and writes, per case, the K30 host calls in order and the state after.
// Here the same cases run the ported Mission (retail_mission_lifecycle.h) over the production host, whose
// owners are the native ones: the application RetailMenuManager / RetailCameraManager / TouchScreenBase /
// bIsInCutscene, a K11 RetailWorldHud over a RetailHud of huds.bsprite, the CHudManager RetailReward,
// a K13 RetailAchievementState of the retail catalogue, RetailSaveGame over a fresh save directory and
// the intro ASprite read from the retail data. The test doubles are the other-cluster dependencies (K12
// sound, K31 Reward host, K33 targets, K41 SaveGame source, the K42 MenuFX host) and the session rows
// (ScriptManager / WantedLevelManager / Player words), whose production binding the world session test
// checks (tests/world_session.cpp, "K30").
//
//   world_host_mission_test --assets <retail data>
#include "world_host_mission.h"

#include "IFileStream.h"
#include "TouchScreenBase.h"
#include "../core/Rect.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_camera.h"
#include "retail_menu.h"
#include "retail_save.h"
#include "retail_script_vm.h"
#include "retail_sprite.h"
#include "retail_weapon_manager.h"
#include "win32_touch.h"
#include "world_host_hud.h"
#include "session_test_support.h"

#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <process.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleRow {
    const char *section, *line;
};
const OracleRow oracle[] = {
#include "world_host_mission_original.inc"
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
std::vector<std::string> oracleRows(const std::string &section) {
    std::vector<std::string> rows;
    for (const auto &row : oracle)
        if (section == row.section)
            rows.push_back(row.line);
    require(!rows.empty(), "no oracle rows for " + section);
    return rows;
}
// PlayerTest::getAmbientSound 0x300e0d per context, as the oracle executed it (the session test checks
// RetailPlayerObject::getAmbientSound against the same rows).
std::int32_t originalAmbientSound(std::int32_t context) {
    const auto key = fmt("context=%d -> ", context);
    for (const auto &row : oracle)
        if (std::string(row.section) == "getAmbientSound" && std::string(row.line).rfind(key, 0) == 0)
            return std::stoi(std::string(row.line).substr(key.size()));
    throw std::runtime_error("no getAmbientSound row for context " + std::to_string(context));
}

// ---------------------------------------------------------------- dependencies (test doubles)
struct Log {
    std::vector<std::string> calls;
};
struct Sound final : RetailWorldMissionSound { // K12
    void stop(std::int32_t) override {}
    void playPriorityAudio(std::int32_t) override {}
    void play(std::int32_t, bool) override {}
    void unloadAllSounds() override {}
};
// K41: SaveGame::SampleAndSave's first read; with no loaded game nothing else is read or written.
struct SaveSource final : RetailSaveSource {
    std::int32_t gameLoadedReads = 0;
    [[noreturn]] static void unread(const char *what) {
        throw std::logic_error(std::string("SaveGame::SampleAndSave read ") + what + " with no game loaded");
    }
    bool gameLoaded() override { return ++gameLoadedReads, false; }
    std::int32_t scriptCount() override { unread("scriptCount"); }
    std::optional<std::int32_t> savedScript(std::int32_t) override { unread("savedScript"); }
    std::int32_t cash() override { unread("cash"); }
    std::int32_t ammo(std::int32_t, std::int32_t) override { unread("ammo"); }
    RetailSaveWeaponState weapon(std::int32_t, std::int32_t) override { unread("weapon"); }
    std::int32_t contextArmor(std::int32_t) override { unread("contextArmor"); }
    SavePosition position() override { unread("position"); }
    bool flag(RetailSaveFlag) override { unread("flag"); }
    std::int32_t statCount() override { unread("statCount"); }
    std::int32_t stat(std::int32_t) override { unread("stat"); }
    std::int32_t achievementCount() override { unread("achievementCount"); }
    bool achievementCompleted(std::int32_t) override { unread("achievementCompleted"); }
    std::int32_t context() override { unread("context"); }
    std::int32_t weaponLimit() override { unread("weaponLimit"); }
    std::uint8_t playerFlag383() override { unread("playerFlag383"); }
};
struct RewardHost final : RetailRewardHost { // K31
    std::vector<std::int32_t> animations, cash;
    bool inCinematic() override { throw std::logic_error("Reward::update is not a K30 callee"); }
    void setAnimation(std::int32_t id) override { animations.push_back(id); }
    void updateAnimation(std::int32_t) override { throw std::logic_error("Reward::update is not a K30 callee"); }
    bool animationOver() override { throw std::logic_error("Reward::update is not a K30 callee"); }
    void setCash(std::int32_t amount) override { cash.push_back(amount); }
    void showCash() override { throw std::logic_error("Reward::update is not a K30 callee"); }
    void hideCash() override { throw std::logic_error("Reward::update is not a K30 callee"); }
};
struct Targets final : RetailWorldMissionTargets { // K33
    std::optional<RetailMissionTargetState> state; // OG-753
    std::optional<RetailMissionTargetState> target(std::string_view) override {
        if (!state)
            throw std::logic_error("no case evaluates a target condition");
        return state;
    }
};
// K42: the MenuFX of MenuManager::setText. Every text field exists and starts hidden.
struct MenuHost final : RetailMenuHost {
    std::array<char, retailMenuTextSlots> fields{};
    [[noreturn]] static void unused(const char *what) { throw std::logic_error(std::string("RetailMenuHost::") + what); }
    std::int32_t depth() override { unused("depth"); }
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
    std::string shown; // OG-753: the last text of a field
    void setMenuText(RetailFxRef, const char *text, bool) override { shown = text; }
    std::optional<std::int32_t> textHeight(RetailFxRef) override { unused("textHeight"); }
    std::optional<std::int32_t> textY(RetailFxRef) override { unused("textY"); }
    void setTextY(RetailFxRef, double) override { unused("setTextY"); }
    std::int32_t screenHeight() override { unused("screenHeight"); }
    const char *string(std::int32_t id) override {
        if (id != 1234)
            unused("string");
        return "come back";
    }
};
// Application +0x2c: a TouchScreenBase that records the region checkScreenPress asks about.
struct Touch final : TouchScreenBase {
    std::optional<std::array<float, 4>> rect;
    short getLeftBound() const override { return 0; }
    short getRightBound() const override { return 479; }
    short getTopBound() const override { return 0; }
    short getBottomBound() const override { return 319; }
    bool isRegionPressed(const irr::core::rect<float> &region) const override {
        const_cast<Touch *>(this)->rect = std::array<float, 4>{region.UpperLeftCorner.X, region.UpperLeftCorner.Y,
                                                               region.LowerRightCorner.X, region.LowerRightCorner.Y};
        return TouchScreenBase::isRegionPressed(region);
    }
    bool anyActive() const { return getTouchIDList().count != 0; }
};
struct HudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { throw std::logic_error("walking HUD reads no vehicle"); }
};
struct HudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { throw std::logic_error("no HUD transition"); }
    void enableAccelerometer() override { throw std::logic_error("no driving HUD"); }
    void disableAccelerometer() override { throw std::logic_error("no driving HUD"); }
};
// The session rows: ScriptManager +0x10 / +0x14 (the latter over the ported RetailScriptVm), the
// WantedLevelManager reset, the Player words and the K13 state.
struct Session final : RetailWorldMissionSession {
    bool cinematic = false;
    RetailScriptVm vm{{}};
    std::int32_t resets = 0;
    RetailPlayerWeaponState words;
    std::vector<RetailLevelObject *> photos;
    std::int32_t context = 0;
    std::array<float, 3> position{};
    RetailAchievementState &state;
    explicit Session(RetailAchievementState &s) : state(s) {}
    bool inCinematic() override { return cinematic; }
    bool blockingCommandsSkipped() override { return vm.areBlockingCommandsSkipped(); }
    void resetWantedLevel() override { ++resets; }
    RetailPlayerWeaponState &playerWeaponWords() override { return words; }
    void clearPlayerPhotoTargets() override { photos.clear(); } // PlayerTest +0x1e4 clear
    std::int32_t playerAmbientSound() override { return originalAmbientSound(context); }
    std::array<float, 3> playerPosition() override { return position; }
    // OG-321: the StayWithin Player reads (the OG-753 case has him on foot).
    std::uint32_t playerFlags240() override { return 0; }
    bool playerHasVehicle() override { throw std::logic_error("no StayWithin: PlayerTest::getVehicle"); }
    std::array<float, 3> playerVehiclePosition() override { throw std::logic_error("no StayWithin: Vehicle GetPosition"); }
    RetailAchievementState &achievements() override { return state; }
};

// The K30 calls in oracle vocabulary, forwarded to the production host (introAnimation is a Mission
// field read in the original, not a call, so it is not logged).
struct Logged final : RetailMissionHost {
    RetailWorldMissionHost &h;
    std::vector<std::string> &log;
    Logged(RetailWorldMissionHost &host, std::vector<std::string> &calls) : h(host), log(calls) {}
    void clearInCutscene() override { log.push_back("clearInCutscene"), h.clearInCutscene(); }
    void sampleAndSave() override { log.push_back("sampleAndSave"), h.sampleAndSave(); }
    void setText(std::int32_t s, std::int32_t id) override { log.push_back(fmt("setText %d %d", s, id)), h.setText(s, id); }
    void setTouchScreenInputs(bool b) override {
        log.push_back(fmt("setTouchScreenInputs %d", b ? 1 : 0)), h.setTouchScreenInputs(b);
    }
    void loadIntroSprite(const std::string &name) override {
        if (h.introSprite())
            log.push_back("delete introSprite");
        log.push_back("loadIntroSprite " + name);
        h.loadIntroSprite(name);
    }
    void setIntroAnimation(std::int32_t id) override { log.push_back(fmt("setIntroAnimation %d", id)), h.setIntroAnimation(id); }
    void restartIntroAnimation() override { log.push_back("restartIntroAnimation"), h.restartIntroAnimation(); }
    std::int32_t introAnimation() override { return h.introAnimation(); }
    bool introAnimationOver() override { return log.push_back("introAnimationOver"), h.introAnimationOver(); }
    void updateIntroAnimation(std::int32_t e) override { log.push_back("updateIntroAnimation"), h.updateIntroAnimation(e); }
    void drawIntroAnimation() override { log.push_back("drawIntroAnimation"), h.drawIntroAnimation(); }
    void soundStop(std::int32_t s) override { log.push_back(fmt("soundStop %d", s)), h.soundStop(s); }
    void playPriorityAudio(std::int32_t s) override { log.push_back(fmt("playPriorityAudio %d", s)), h.playPriorityAudio(s); }
    void playSound(std::int32_t s, bool loop) override {
        log.push_back(fmt("playSound %d %d", s, loop ? 1 : 0)), h.playSound(s, loop);
    }
    bool hudVisible() override { return log.push_back("hudVisible"), h.hudVisible(); }
    void hideHud() override { log.push_back("hideHud"), h.hideHud(); }
    void showHud() override { log.push_back("showHud"), h.showHud(); }
    void resetWantedLevel() override { log.push_back("resetWantedLevel"), h.resetWantedLevel(); }
    bool screenPressed() override { return log.push_back("screenPressed"), h.screenPressed(); }
    bool blockingCommandsSkipped() override { return log.push_back("blockingCommandsSkipped"), h.blockingCommandsSkipped(); }
    bool inCinematic() override { return log.push_back("inCinematic"), h.inCinematic(); }
    void unloadAllSounds() override { log.push_back("unloadAllSounds"), h.unloadAllSounds(); }
    void clearPhotoTargets() override { log.push_back("clearPhotoTargets"), h.clearPhotoTargets(); }
    void addCash(std::int32_t a, std::int32_t d) override { log.push_back(fmt("addCash %d %d", a, d)), h.addCash(a, d); }
    void recordMissionCash(std::int32_t a) override { log.push_back(fmt("recordMissionCash %d", a)), h.recordMissionCash(a); }
    void recordMissionEnded() override { log.push_back("recordMissionEnded"), h.recordMissionEnded(); }
    std::int32_t ambientSound() override { return log.push_back("ambientSound"), h.ambientSound(); }
    bool evaluateCondition(std::int32_t i, std::int32_t e) override {
        return log.push_back(fmt("evaluateCondition %d", i)), h.evaluateCondition(i, e);
    }
    std::int32_t conditionCause(std::int32_t i) override { return log.push_back(fmt("conditionCause %d", i)), h.conditionCause(i); }
    void drawCondition(std::int32_t i) override { log.push_back(fmt("drawCondition %d", i)), h.drawCondition(i); }
    void deleteCondition(std::int32_t i) override { log.push_back(fmt("deleteCondition %d", i)), h.deleteCondition(i); }
    std::array<std::int32_t, 2> screenDimensions() override { return log.push_back("screenDimensions"), h.screenDimensions(); }
    void drawRectangle(std::uint8_t a, std::int32_t w, std::int32_t ht) override {
        log.push_back(fmt("drawRectangle %d %d %d", a, w, ht)), h.drawRectangle(a, w, ht);
    }
};

// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og217_world_host_mission"); }
RetailSprite readSprite(ResourceFileSystem &files, const char *name) {
    const std::unique_ptr<IFileStream> file(files.openResource(name));
    require(file != nullptr, name);
    return readRetailSprite(*file);
}

// The oracle's Structs::Mission records (og217_oracle.py RECORDS and the end cases' third record).
std::vector<CityMissionDefinition> records(bool third) {
    std::vector<CityMissionDefinition> out{{13, 250, 0x2222, "", 0, 0, "huds.bsprite", 0x3333, 0},
                                           {14, 900, 0x2223, "", 0, 0, "huds.bsprite", 0x3334, 0}};
    if (third)
        out.push_back({15, 0, 0x2224, "", 0, 0, "huds.bsprite", 0x3335, 0});
    return out;
}

struct MissionSetup {
    std::int32_t state = 0, id = -1, u8 = 0, u12 = 0, u16 = 0, message = -1, conditions = 0;
    bool hudWasVisible = false, skipFade = false;
    std::string sprite;
};
struct WorldSetup {
    bool hudVisible = true, cinematic = false, pressed = false, rich = false;
    std::int32_t cursor = 0, cash = 100, context = 0;
    std::array<std::int32_t, 2> screen{480, 320};
};

struct Application {
    ResourceFileSystem &files;
    RetailSprite &hudSprite;
    RetailAchievementState achievements;
    Sound sound;
    SaveSource save;
    RetailReward reward{13};
    RewardHost rewardHost;
    Targets targets;
    MenuHost menuHost;
    RetailMenuManager menu{menuHost};
    RetailCameraManager camera;
    Touch touch;
    RetailHud hud{hudSprite};
    bool inCutscene = true;
    HudPlayer hudPlayer;
    HudControls hudControls;
    RetailWorldHud worldHud{hud, inCutscene, hudPlayer, hudControls};
    Session session{achievements};
    std::array<std::int32_t, 2> screen{480, 320};
    RetailWorldMissionHost host{RetailWorldMissionOwners{
        session, files, menu, camera, touch, inCutscene, worldHud,
        RetailWorldMissionDependencies{sound, save, reward, rewardHost, targets, [this] { return screen; }}}};
    RetailMissionTextState text;
    RetailMission mission{text};
    std::vector<std::string> calls;
    Logged logged{host, calls};
    RetailMissionTextState before;

    Application(ResourceFileSystem &f, RetailSprite &sprite, const WorldSetup &w)
        : files(f), hudSprite(sprite), achievements(readRetailAchievements(f)) {
        if (w.hudVisible)
            worldHud.show();
        else
            worldHud.hide();
        inCutscene = true;
        session.cinematic = w.cinematic;
        for (std::int32_t i = 0; i < w.cursor; ++i)
            session.vm.skipBlockingCommands(); // ScriptManager::skipBlockingCommands 0x33d035
        session.words.richAsCroesus = w.rich;
        session.words.cash = w.cash;
        session.context = w.context;
        // PlayerTest +0x1e4: two photo targets (the oracle's used = 2).
        session.photos = {nullptr, nullptr};
        screen = w.screen;
        if (w.pressed)
            touch.touchBegan(Point2D<short>(200, 100), 0);
    }
    void setMission(const MissionSetup &m, bool third) {
        mission.load(records(third));
        for (std::int32_t i = 0; i < m.conditions; ++i)
            require(retailMissionRegisterCondition(mission, host.conditions(), RetailMissionCondition{RetailBeQuick{1000}},
                                                   {}, -1),
                    "Mission::registerCondition");
        auto fields = mission.fields();
        fields.currentMissionId = m.id;
        fields.unknown16 = m.u16;
        fields.state = m.state;
        fields.hudWasVisible = m.hudWasVisible;
        fields.skipFade = m.skipFade;
        fields.introSpriteName = m.sprite;
        mission.setFields(fields);
        text.unknown8 = m.u8;
        text.unknown12 = m.u12;
        text.currentMessage = m.message;
        text.lastObjectiveText = -1;
        before = text;
        // The original's introSprite / introAnimation.sprite for a mission that already loaded one.
        if (!m.sprite.empty())
            host.loadIntroSprite(m.sprite);
    }
    void stateRows(std::vector<std::string> &rows) {
        const auto f = mission.fields();
        rows.push_back(fmt("= mission id=%d u8=%d u12=%d u16=%d message=%d objective=%d state=%d conditions=%d cause=%d "
                           "hudWasVisible=%d skipFade=%d",
                           f.currentMissionId, text.unknown8, text.unknown12, f.unknown16, text.currentMessage,
                           text.lastObjectiveText, f.state, f.conditionCount, f.lastFailureCause, f.hudWasVisible ? 1 : 0,
                           f.skipFade ? 1 : 0));
        const auto &a = host.introAnimationObject();
        rows.push_back(fmt("= intro anim=%d frame=%g limit=%d speed=%g step=%g pos=%g,%g,%g", a.animation, a.frame,
                           a.frameLimit, a.speed, a.frameStep, a.x, a.y, a.z));
        rows.push_back("= introSprite " + (f.introSpriteName.empty() ? std::string("-") : f.introSpriteName));
        rows.push_back(fmt("= inCutscene %d", inCutscene ? 1 : 0));
        const auto sets = text.hudRequests - before.hudRequests, clears = text.hudClears - before.hudClears;
        rows.push_back(fmt("= message172 sets=%u last=%s clears=%u lastClear=%s", sets,
                           sets ? fmt("%d,%d,%d", text.hud.textId, text.hud.durationMs, text.hud.slot).c_str() : "-",
                           clears, clears ? (text.hudClearAnimation ? "1" : "0") : "-"));
        playerRows(rows);
    }
    void playerRows(std::vector<std::string> &rows) {
        rows.push_back(fmt("= cash %d", session.words.cash));
        std::string cash;
        for (const auto c : rewardHost.cash)
            cash += (cash.empty() ? "" : ",") + std::to_string(c);
        rows.push_back(fmt("= reward timer=%d anim=%d active=%d setCash=%s", reward.timer, reward.currentAnimation,
                           reward.active ? 1 : 0, cash.empty() ? "-" : cash.c_str()));
        rows.push_back(std::string("= photoTargets ") + (session.photos.empty() ? "cleared" : "kept"));
    }
    void touchRow(std::vector<std::string> &rows) {
        if (touch.rect)
            rows.push_back(fmt("= touch rect %g,%g,%g,%g cleared=%d press=%d", (*touch.rect)[0], (*touch.rect)[1],
                               (*touch.rect)[2], (*touch.rect)[3], touch.anyActive() ? 0 : 1,
                               host.lastScreenPress() ? 1 : 0));
    }
};

std::size_t compared = 0;
void compare(const std::string &section, const std::vector<std::string> &rows) {
    const auto expected = oracleRows(section);
    std::string diff;
    for (std::size_t i = 0; i < std::max(expected.size(), rows.size()); ++i) {
        const auto &e = i < expected.size() ? expected[i] : std::string("<none>");
        const auto &n = i < rows.size() ? rows[i] : std::string("<none>");
        if (e != n)
            diff += "\n  [" + std::to_string(i) + "] original: " + e + "\n      native:   " + n;
    }
    require(diff.empty(), section + " differs from the original:" + diff);
    compared += rows.size();
    std::cout << "  " << section << ": " << rows.size() << " rows match\n";
}

void run(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory, freshSaves());
    RetailSprite huds = readSprite(files, "huds.bsprite");

    // ---- Mission::idle 0x3365a5 (ScriptManager::missionIdle, resetGame's first statement)
    for (const std::int32_t n : {0, 2}) {
        Application app(files, huds, {});
        app.setMission({4, 3, 500, 700, 0, 7, n}, false);
        app.mission.idle(app.logged);
        std::vector<std::string> rows = app.calls;
        app.stateRows(rows);
        require(app.host.conditions().size() == 0, "Mission::clearConditions deletes the condition objects");
        require(app.menu.textIds[10] == -1 && app.menu.textIds[9] == -1, "MenuManager::setText(10 / 9, -1)");
        compare(fmt("idle%d", n), rows);
    }

    // ---- Mission::start 0x3363d1
    struct Start {
        const char *name;
        std::int32_t id, duration;
        bool visible, skipFade;
        const char *sprite;
    };
    for (const auto &c : {Start{"startNew", 0, -1, true, false, ""}, Start{"startSkipFade", 0, -1, false, true, ""},
                          Start{"startSameSprite", 1, 2000, true, false, "huds.bsprite"},
                          Start{"startOtherSprite", 0, -1, true, false, "chapter1.bsprite"},
                          Start{"startOutOfRange", 2, -1, true, false, ""}}) {
        WorldSetup w;
        w.hudVisible = c.visible;
        Application app(files, huds, w);
        MissionSetup m;
        m.skipFade = c.skipFade;
        m.sprite = c.sprite;
        app.setMission(m, false);
        const bool result = app.mission.start(app.logged, c.id, c.duration);
        std::vector<std::string> rows = app.calls;
        rows.push_back(fmt("= result %d", result ? 1 : 0));
        app.stateRows(rows);
        if (result) {
            require(app.save.gameLoadedReads == 1, "SaveGame::SampleAndSave read GSLoading::isGameLoaded");
            require(!app.camera.touchScreenInputs, "CameraManager::setTouchScreenInputs(false)");
            require(app.host.introSprite() && app.host.introSpriteName() == "huds.bsprite",
                    "introSprite is the record's ASprite");
            require(app.session.resets == 1, "WantedLevelManager::resetWantedLevel");
            require(!app.hud.isVisible(), "CHudManager::hide when the HUD was visible");
        }
        compare(c.name, rows);
    }

    // ---- Mission::update 0x3365f1
    struct Update {
        const char *name;
        MissionSetup m;
        WorldSetup w;
    };
    const auto ms = [](std::int32_t state, std::int32_t u8, std::int32_t u12, std::int32_t message, bool visible) {
        MissionSetup m;
        m.state = state, m.id = 0, m.u8 = u8, m.u12 = u12, m.message = message, m.hudWasVisible = visible;
        return m;
    };
    const auto ws = [](std::int32_t cursor, bool pressed, bool cinematic, std::array<std::int32_t, 2> screen) {
        WorldSetup w;
        w.cursor = cursor, w.pressed = pressed, w.cinematic = cinematic, w.screen = screen;
        return w;
    };
    const std::array<std::int32_t, 2> s480{480, 320}, s568{568, 320};
    const Update updates[] = {
        {"update1Timeout", ms(1, 10, 500, 0x3333, false), ws(0, false, false, s480)},
        {"update1Skipped", ms(1, 1000, 1000, 0x3333, false), ws(1, false, false, s480)},
        {"update1Wait", ms(1, 1000, 1000, 0x3333, false), ws(0, false, false, s480)},
        {"update2Press", ms(2, 2000, 3000, 0x3333, true), ws(0, true, false, s480)},
        {"update2PressWide", ms(2, 2000, 3000, 0x3333, false), ws(0, true, false, s568)},
        {"update2Skip", ms(2, 2000, 3000, 0x3333, true), ws(2, false, false, s480)},
        {"update2SkipCinematic", ms(2, 2000, 3000, 0x3333, true), ws(1, false, true, s480)},
        {"update2Wait", ms(2, 2000, 3000, 0x3333, false), ws(0, false, false, s480)},
        {"update3Done", ms(3, 5, 1000, -1, true), ws(0, false, false, s480)},
        {"update3HudHidden", ms(3, 5, 1000, -1, false), ws(0, false, false, s480)},
        {"update3Wait", ms(3, 900, 1000, -1, true), ws(0, false, false, s480)},
        {"update5Done", ms(5, 0, 3000, 0x2222, false), ws(0, false, false, s480)},
        {"update5Wait", ms(5, 3000, 3000, 0x2222, false), ws(0, false, false, s480)},
    };
    for (const auto &c : updates) {
        Application app(files, huds, c.w);
        app.setMission(c.m, false);
        app.mission.update(app.logged, 16);
        std::vector<std::string> rows = app.calls;
        app.touchRow(rows);
        app.stateRows(rows);
        compare(c.name, rows);
    }

    // ---- Mission::end 0x336961
    struct End {
        const char *name;
        MissionSetup m;
        WorldSetup w;
    };
    const auto me = [](std::int32_t id, std::int32_t state, std::int32_t conditions, std::int32_t u8, std::int32_t u12,
                       std::int32_t message) {
        MissionSetup m;
        m.id = id, m.state = state, m.conditions = conditions, m.u8 = u8, m.u12 = u12, m.message = message;
        return m;
    };
    const auto we = [](bool rich, std::int32_t cash, std::int32_t context) {
        WorldSetup w;
        w.rich = rich, w.cash = cash, w.context = context;
        return w;
    };
    const End ends[] = {
        {"endReward", me(0, 4, 1, 100, 200, 5), we(false, 100, 0)},
        {"endRichReward", me(1, 4, 0, 100, 200, -1), we(true, 100, 0)},
        {"endContext1", me(0, 4, 0, 0, 0, -1), we(false, -50, 1)},
        {"endNone", me(-1, 0, 0, 0, 0, -1), we(false, 100, 0)},
    };
    for (const auto &c : ends) {
        Application app(files, huds, c.w);
        app.setMission(c.m, true);
        const auto stat8 = app.achievements.stat(8), stat49 = app.achievements.stat(49);
        const bool result = app.mission.end(app.logged);
        std::vector<std::string> rows = app.calls;
        rows.push_back(fmt("= result %d", result ? 1 : 0));
        app.stateRows(rows);
        if (result) {
            const auto reward = records(true)[static_cast<std::size_t>(c.m.id)].cashReward;
            require(app.achievements.stat(8) == stat8 + reward && app.achievements.stat(49) == stat49 + 1,
                    "AchievementManager::recordMissionCash / recordMissionEnded on the K13 state");
            require(app.session.resets == 1, "WantedLevelManager::resetWantedLevel");
        }
        compare(c.name, rows);
    }

    // ---- the K30 callee bodies
    for (const bool rich : {false, true})
        for (const std::int32_t amount : {-5, 0, 250}) {
            WorldSetup w;
            w.rich = rich;
            Application app(files, huds, w);
            app.host.addCash(amount, 3000);
            std::vector<std::string> rows;
            app.playerRows(rows);
            compare(fmt("addCash rich=%d amount=%d", rich ? 1 : 0, amount), rows);
        }
    {
        Application app(files, huds, {});
        app.host.clearPhotoTargets();
        std::vector<std::string> rows;
        app.playerRows(rows);
        compare("clearPhotoTargets", rows);
    }
    {
        std::vector<std::string> rows;
        for (const bool pressed : {false, true})
            for (const auto &screen : {s480, s568}) {
                Application app(files, huds, ws(0, pressed, false, screen));
                const bool result = app.host.screenPressed();
                const auto &r = *app.touch.rect;
                rows.push_back(fmt("pressed=%d screen=%dx%d -> %d rect %g,%g,%g,%g cleared=%d press=%d", pressed ? 1 : 0,
                                   screen[0], screen[1], result ? 1 : 0, r[0], r[1], r[2], r[3],
                                   app.touch.anyActive() ? 0 : 1, app.host.lastScreenPress() ? 1 : 0));
            }
        compare("checkScreenPress", rows);
    }
    {
        // ScriptManager +0x14 over RetailScriptVm::skipBlockingCommands (a negative cursor is not reachable
        // through the ported commands; the oracle's cursor=-1 row is not compared).
        std::vector<std::string> rows;
        for (const std::int32_t cursor : {0, 1, 3}) {
            Application app(files, huds, ws(cursor, false, false, s480));
            rows.push_back(fmt("cursor=%d -> %d", cursor, app.host.blockingCommandsSkipped() ? 1 : 0));
        }
        auto expected = oracleRows("areBlockingCommandsSkipped");
        expected.pop_back();
        require(expected == rows, "ScriptManager::areBlockingCommandsSkipped differs from the original");
        compared += rows.size();
        std::cout << "  areBlockingCommandsSkipped: " << rows.size() << " rows match\n";
    }

    // ---- Mission::draw's recorded driver calls and the intro AnimObject over introSprite
    {
        Application app(files, huds, {});
        app.setMission({}, false);
        require(app.mission.start(app.logged, 0, -1), "Mission::start(0)");
        app.mission.draw(app.host); // state 1: the fade rectangle
        app.text.unknown8 = 0;
        app.mission.update(app.host, 16); // state 2: the intro
        app.mission.draw(app.host);
        const auto draws = app.host.takeDraws();
        require(draws.size() == 3 && draws[0].op == RetailMissionOverlayDraw::Op::rectangle && draws[0].width == 480 &&
                    draws[0].height == 320 && draws[1].op == RetailMissionOverlayDraw::Op::rectangle &&
                    draws[1].alpha == 255 && draws[2].op == RetailMissionOverlayDraw::Op::introFrame &&
                    draws[2].commands.size() == 1,
                "Mission::draw: draw2DRectangle, then the intro AnimObject::Draw over introSprite");
        const auto over = app.host.introAnimationOver();
        app.host.updateIntroAnimation(16);
        std::cout << "  Mission::draw: rectangle alpha " << int(draws[0].alpha) << ", intro frame "
                  << draws[2].commands[0].frame << ", intro over " << over << ", frame after update "
                  << app.host.introAnimationObject().frame << '\n';
    }
    // ---- OG-753: the conditions write their texts into the application's MenuManager and clear the Player's photo targets
    {
        Application app(files, huds, {});
        app.setMission({}, false);
        const auto add = [&](RetailMissionCondition condition, const char *target) {
            require(retailMissionRegisterCondition(app.mission, app.host.conditions(), std::move(condition), target, -1),
                    "OG-753: registered");
        };
        const auto text = [&](std::int32_t slot) {
            const char *value = app.menu.getText(slot);
            return value ? std::string(value) : std::string("-");
        };
        app.targets.state = RetailMissionTargetState{};
        add(RetailPhotographQuickly{61000}, "npc");
        require(app.host.evaluateCondition(0, 100) && text(15) == "01:01:0" && app.menuHost.shown == "01:01:0" &&
                    app.session.photos.size() == 2,
                "OG-753: the timer of PhotographQuickly is in slot 15");
        app.targets.state->photographed = true;
        require(app.host.evaluateCondition(0, 100) && text(15) == "-" && app.session.photos.empty(),
                "OG-753: the photograph clears slot 15 and PlayerTest +0x1e4");
        retailMissionClearConditions(app.mission, app.host, app.host.conditions());

        add(RetailStayWithin(5000, 1234), "marker");
        app.session.position = {6000, 0, 0};
        require(app.host.evaluateCondition(0, 100) && text(16) == "come back" && text(15) == "00:09:9",
                "OG-753: StayWithin shows its warning and its timer");
        retailMissionClearConditions(app.mission, app.host, app.host.conditions());
        require(text(15) == "-" && text(16) == "-", "OG-753: the destructor of StayWithin clears both slots");
        std::cout << "  OG-753: condition texts and photo targets\n";
    }
    std::cout << "world_host_mission: " << compared << " rows match the original\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets")
                assets = argv[i + 1];
        if (assets.empty()) {
            std::cerr << "usage: world_host_mission_test --assets <retail data>\n";
            return 2;
        }
        run(assets);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_mission: " << e.what() << '\n';
        return 1;
    }
}
