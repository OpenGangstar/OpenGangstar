// OG-218 (cluster K31): RetailWorldRewardHost, RetailWorldReviveHost and RetailWorldMissionManagerHost
// (world_host_mission_flow.h) against original execution (tests/world_host_mission_flow_original.inc,
// port/build/reviews/OG-218/og218_oracle.py).
//
// The oracle runs the original Reward::Reward / setMessage / update, Revive::Revive / update,
// ScriptManager::update's s_failure block and its +0x28 / +0x40 tail, and ScriptManager::respawnFromBustedOrDie
// with their callee bodies (Cash, AnimObject, PlayerTest cash / switch lock, ScriptManager findScript /
// skip button, Mission::idle) and writes, per case, the calls that leave K31 in order and the object
// state after each step. Here the same cases run the ported RetailReward / RetailRevive /
// RetailMissionManager over the K31 hosts. The test doubles are the owners the hosts reach through
// interfaces (session rows, MenuManager, ScriptManager::setup objects, StateMachine), which record the
// oracle's event vocabulary; the sprite is a synthetic huds.bsprite with the oracle's animation durations.
#include "world_host_mission_flow.h"

#include "retail_state_machine.h"
#include "retail_weapon_manager.h"

#include <cstdarg>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleRow {
    const char *section, *line;
};
const OracleRow oracle[] = {
#include "world_host_mission_flow_original.inc"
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
int checkedSections = 0;
void compare(const std::string &section, const std::vector<std::string> &rows) {
    const auto expected = oracleRows(section);
    for (std::size_t i = 0; i < expected.size() || i < rows.size(); ++i) {
        const auto want = i < expected.size() ? expected[i] : std::string("<end>");
        const auto got = i < rows.size() ? rows[i] : std::string("<end>");
        require(want == got, section + " row " + std::to_string(i) + ": original \"" + want + "\", port \"" + got + "\"");
    }
    ++checkedSections;
}
template <class F> void requireThrows(F &&call, const std::string &needle, const std::string &what) {
    try {
        call();
    } catch (const std::logic_error &e) {
        require(std::string(e.what()).find(needle) != std::string::npos,
                what + ": message \"" + e.what() + "\" does not name " + needle);
        return;
    }
    throw std::runtime_error(what + " did not throw");
}

// ASprite::GetAnimDuration of the oracle's huds.bsprite (og218_oracle.py DURATIONS).
RetailSprite testSprite() {
    RetailSprite sprite;
    for (std::uint16_t i = 0; i < 24; ++i) {
        std::uint8_t duration = 4;
        if (i == 12 || i == 14)
            duration = 2;
        if (i == 13 || i == 20)
            duration = 3;
        sprite.animations.push_back({i, 1, {}, {}});
        sprite.animationFrames.push_back({0, {duration, 0, 0, 0, 0, 0, 0}});
    }
    return sprite;
}

// ---------------------------------------------------------------- the owners (test doubles)
using Log = std::vector<std::string>;

[[noreturn]] void notK31(const char *callee) {
    throw std::logic_error(std::string("Mission::idle does not reach ") + callee);
}
struct MissionHost final : RetailMissionHost { // K30: Mission::idle reaches setText only
    Log &log;
    explicit MissionHost(Log &log) : log(log) {}
    void clearInCutscene() override { notK31("clearInCutscene"); }
    void sampleAndSave() override { notK31("sampleAndSave"); }
    void setText(std::int32_t slot, std::int32_t id) override { log.push_back(fmt("setText %d %d", slot, id)); }
    void setTouchScreenInputs(bool) override { notK31("setTouchScreenInputs"); }
    void loadIntroSprite(const std::string &) override { notK31("loadIntroSprite"); }
    void setIntroAnimation(std::int32_t) override { notK31("setIntroAnimation"); }
    void restartIntroAnimation() override { notK31("restartIntroAnimation"); }
    std::int32_t introAnimation() override { notK31("introAnimation"); }
    bool introAnimationOver() override { notK31("introAnimationOver"); }
    void updateIntroAnimation(std::int32_t) override { notK31("updateIntroAnimation"); }
    void drawIntroAnimation() override { notK31("drawIntroAnimation"); }
    void soundStop(std::int32_t) override { notK31("soundStop"); }
    void playPriorityAudio(std::int32_t) override { notK31("playPriorityAudio"); }
    void playSound(std::int32_t, bool) override { notK31("playSound"); }
    bool hudVisible() override { notK31("hudVisible"); }
    void hideHud() override { notK31("hideHud"); }
    void showHud() override { notK31("showHud"); }
    void resetWantedLevel() override { notK31("resetWantedLevel"); }
    bool screenPressed() override { notK31("screenPressed"); }
    bool blockingCommandsSkipped() override { notK31("blockingCommandsSkipped"); }
    bool inCinematic() override { notK31("inCinematic"); }
    void unloadAllSounds() override { notK31("unloadAllSounds"); }
    void clearPhotoTargets() override { notK31("clearPhotoTargets"); }
    void addCash(std::int32_t, std::int32_t) override { notK31("addCash"); }
    void recordMissionCash(std::int32_t) override { notK31("recordMissionCash"); }
    void recordMissionEnded() override { notK31("recordMissionEnded"); }
    std::int32_t ambientSound() override { notK31("ambientSound"); }
    bool evaluateCondition(std::int32_t, std::int32_t) override { notK31("evaluateCondition"); }
    std::int32_t conditionCause(std::int32_t) override { notK31("conditionCause"); }
    void drawCondition(std::int32_t) override { notK31("drawCondition"); }
    void deleteCondition(std::int32_t) override { notK31("deleteCondition"); }
    std::array<std::int32_t, 2> screenDimensions() override { notK31("screenDimensions"); }
    void drawRectangle(std::uint8_t, std::int32_t, std::int32_t) override { notK31("drawRectangle"); }
};

struct Session final : RetailWorldMissionFlowSession {
    Log &log;
    MissionHost host;
    std::int32_t cinematic = 0;           // ScriptManager +0x10
    std::map<std::int32_t, std::int32_t> scripts; // Script +0x34 of the 92-script table
    std::int32_t scriptCount = 92;
    std::int32_t rewinds = 0;
    std::int32_t wanted = 0;
    RetailPlayerWeaponState words;
    std::uint32_t flags = 0;
    bool unknown424 = false;
    std::array<std::int32_t, 2> armor{150, 160};
    std::int32_t context = 0;
    std::int32_t keepCost = 0;
    RetailMissionTextState text;
    RetailMission missionObject{text};
    float shake = 1000.0f;
    bool throwPlayer = false;

    explicit Session(Log &log) : log(log), host(log) {}
    bool inCinematic() override { return cinematic == 1 || cinematic == 2 || cinematic == 3; }
    // OG-327: the K29 owner's ScriptManager::setState (tests/world_host_script_manager.cpp tests its body): an
    // unchanged +0x10 returns at once (0x33f204), as in the original traces (no row); a change is recorded.
    void setScriptManagerState(std::int32_t state) override {
        if (state != cinematic)
            log.push_back(fmt("setState %d", state)), cinematic = state;
    }
    std::optional<std::int32_t> scriptState(std::int32_t id) override {
        if (id < 0 || id >= scriptCount)
            return std::nullopt;
        const auto it = scripts.find(id);
        return it == scripts.end() ? 0 : it->second;
    }
    void rewindRunningScripts() override { ++rewinds; }
    std::int32_t wantedLevel() override { return wanted; }
    RetailPlayerWeaponState &playerWeaponWords(const char *read) override {
        if (throwPlayer)
            throw std::logic_error(std::string(read) + " without a Player");
        return words;
    }
    std::uint32_t playerFlags240() override { return flags; }
    bool playerUnknown424() override { return unknown424; }
    std::int32_t &playerContextArmor() override { return armor.at(static_cast<std::size_t>(context)); }
    void lockAllWeapons() override { log.push_back("lockAllWeapons"); }
    std::int32_t keepWeaponsWhenBustedCost() override { return log.push_back("keepWeaponsCost"), keepCost; }
    void hudSwitchWeapon() override { log.push_back("switchHudWeapon"); }
    void recordCashSpent(std::int32_t amount) override { log.push_back(fmt("recordCashSpent %d", amount)); }
    RetailMission &mission() override { return missionObject; }
    RetailMissionHost &missionHost() override { return host; }
    RetailMissionTextState &messageText() override { return text; }
    float &cameraShakeTimer() override { return shake; }
};

struct Menu final : RetailWorldMissionFlowMenu {
    Log &log;
    explicit Menu(Log &log) : log(log) {}
    void popAll(bool silent) override { log.push_back(fmt("popAll %d", silent ? 1 : 0)); }
    void setText(std::int32_t slot, std::int32_t id) override { log.push_back(fmt("setText %d %d", slot, id)); }
    void clearText(std::int32_t slot) override { log.push_back(fmt("clearText %d", slot)); }
    void hideDialogArrow() override { log.push_back("hideDialogArrow"); }
};

struct Objects final : RetailWorldScriptManagerObjects {
    RetailHudElement button{18, false};
    bool hasButton = false;
    RetailAnimObject intro, character;
    const RetailSprite *sprite = nullptr;
    Objects() {
        intro.frameLimit = 0x00ffffff;
        character.animation = 5;
        character.frameLimit = 0x00ffffff;
    }
    RetailHudElement *skipButton() override { return hasButton ? &button : nullptr; }
    RetailAnimObject &introAnimation() override { return intro; }
    const RetailSprite *introSprite() override { return sprite; }
    RetailAnimObject &characterAnimation() override { return character; }
};

struct States final : RetailWorldMissionFlowStates {
    Log &log;
    explicit States(Log &log) : log(log) {}
    void pushFailure() override { log.push_back("pushFailure"); }
    void pushBustedMenu() override { log.push_back("pushBustedMenu"); }
};

struct World {
    Log log;
    RetailSprite sprite = testSprite();
    Session session{log};
    Menu menu{log};
    Objects objects;
    States states{log};
    std::array<std::int32_t, 2> screen{480, 320};
    RetailWorldMissionFlowOwners owners{session, menu, objects, states, sprite, [this] { return screen; }};
    std::vector<std::string> rows;

    World() { objects.sprite = &sprite; }
    void flush() {
        rows.insert(rows.end(), log.begin(), log.end());
        log.clear();
    }
    void out(const std::string &row) { rows.push_back(row); }
    void anim(const char *name, const RetailAnimObject &a) {
        out(fmt("= %s anim=%d frame=%g limit=%d speed=%g step=%g", name, a.animation, double(a.frame), a.frameLimit,
                double(a.speed), double(a.frameStep)));
    }
    void cash(const char *name, const RetailHudCash &c) {
        std::string frames;
        for (std::size_t i = 0; i < c.characterFrames.size(); ++i)
            frames += (i ? "," : "") + std::to_string(c.characterFrames[i]);
        out(fmt("= %s amount=%d frames=%s first=%d u68=%d u6c=%d u70=%d u74=%d x=%d y=%d left=%d flags=%u frame=%d", name,
                c.amount, frames.c_str(), c.firstFrame, c.unknown68, c.unknown6c, c.unknown70, c.unknown74, c.x, c.y,
                c.leftAligned ? 1 : 0, c.flags, c.frame));
    }
    void player() {
        const auto &w = session.words;
        out(fmt("= player cash=%d rich=%d locked=%d armor=%d,%d", w.cash, w.richAsCroesus ? 1 : 0,
                w.weaponSwitchLocked ? 1 : 0, session.armor[0], session.armor[1]));
    }
    void revive(const RetailRevive &r, const RetailWorldReviveHost &host) {
        out(fmt("= revive state=%d busted=%d time=%d", r.state, r.busted ? 1 : 0, r.cashAnimationTime));
        anim("cashLost", host.animationObject(RetailReviveHost::cashLost));
        anim("cashRemaining", host.animationObject(RetailReviveHost::cashRemaining));
        cash("cash", host.cashObject());
    }
    void message() {
        const auto &t = session.text;
        out(t.hudRequests ? fmt("= message requests=%u last=%d %d %d", t.hudRequests, t.hud.textId, t.hud.durationMs,
                                t.hud.slot)
                          : fmt("= message requests=%u last=-", t.hudRequests));
    }
    void skip() { out(objects.hasButton ? fmt("= skip %u", objects.button.flags) : std::string("= skip -")); }
};

// ---------------------------------------------------------------- Reward
void rewardRows(World &w, RetailWorldRewardHost &host) {
    const auto &r = host.reward();
    w.out(fmt("= reward anim=%d timer=%d current=%d countdown=%d active=%d", r.rewardAnimation, r.timer,
              r.currentAnimation, r.countingDown ? 1 : 0, r.active ? 1 : 0));
    w.anim("animation", host.animationObject());
    w.cash("cash", host.cashObject());
}

void rewardConstructor() {
    for (const std::int32_t width : {480, 800}) {
        World w;
        w.screen = {width, 320};
        RetailWorldRewardHost host(w.owners);
        w.flush();
        rewardRows(w, host);
        compare(fmt("rewardCtor%d", width), w.rows);
    }
}

struct RewardStep {
    bool message;
    double a;
    std::int32_t b;
};
void rewardUpdate(const char *name, std::int32_t cinematic, const std::vector<RewardStep> &steps) {
    World w;
    w.session.cinematic = cinematic;
    RetailWorldRewardHost host(w.owners);
    w.flush();
    for (const auto &step : steps) {
        if (step.message) {
            host.reward().setMessage(host, static_cast<std::int32_t>(step.a), step.b);
            w.flush();
            w.out(fmt("setMessage %d %d", static_cast<std::int32_t>(step.a), step.b));
        } else {
            host.reward().update(host, step.a);
            w.flush();
            w.out(fmt("update %g", step.a));
        }
        rewardRows(w, host);
    }
    compare(name, w.rows);
}

void rewardUpdates() {
    std::vector<RewardStep> steps{{true, 0, 500}, {true, 300, 100}};
    for (int i = 0; i < 6; ++i)
        steps.push_back({false, 16.0, 0});
    for (int i = 0; i < 3; ++i)
        steps.push_back({false, 33.5, 0});
    for (int i = 0; i < 2; ++i)
        steps.push_back({false, 16.0, 0});
    rewardUpdate("rewardUpdate", 0, steps);
    rewardUpdate("rewardCinematic", 1, {{true, 250, 80}, {false, 16.0, 0}, {false, 16.0, 0}});
}

// ---------------------------------------------------------------- Revive
struct ReviveCase {
    const char *name;
    bool busted;
    std::int32_t wanted, cash;
    bool rich;
};
void reviveConstructor() {
    const ReviveCase cases[] = {
        {"reviveDied500", false, 0, 500, false},     {"reviveDied120", false, 3, 120, false},
        {"reviveBustedW2", true, 2, 500, false},     {"reviveBustedW4Poor", true, 4, 180, false},
        {"reviveDiedRich", false, 0, 500, true},     {"reviveDiedNegative", false, 0, -40, false},
    };
    for (const auto &c : cases) {
        World w;
        w.screen = {800, 480};
        w.session.wanted = c.wanted;
        w.session.words.cash = c.cash;
        w.session.words.richAsCroesus = c.rich;
        RetailWorldReviveHost host(w.owners);
        host.construct();
        RetailRevive revive(host, w.session.text, c.busted);
        w.flush();
        w.revive(revive, host);
        w.player();
        compare(c.name, w.rows);
    }
}

struct UpdateStep {
    std::int32_t elapsed;
    std::map<std::int32_t, std::int32_t> scripts;
};
struct UpdateCase {
    const char *name;
    std::int32_t cash;
    bool rich;
    std::optional<bool> skipVisible;
    std::int32_t wanted, keepCost, context;
    std::map<std::int32_t, std::int32_t> scripts;
    bool busted;
    std::vector<UpdateStep> steps;
};
std::vector<UpdateStep> repeat(std::vector<UpdateStep> steps, std::int32_t elapsed, int count) {
    for (int i = 0; i < count; ++i)
        steps.push_back({elapsed, {}});
    return steps;
}
void reviveUpdate(const UpdateCase &c) {
    World w;
    w.session.words.cash = c.cash;
    w.session.words.richAsCroesus = c.rich;
    w.session.wanted = c.wanted;
    w.session.keepCost = c.keepCost;
    w.session.context = c.context;
    w.session.scripts = c.scripts;
    if (c.skipVisible) {
        w.objects.hasButton = true;
        w.objects.button.flags = 8u | (*c.skipVisible ? 1u : 0u);
    }
    RetailWorldReviveHost host(w.owners);
    host.construct();
    RetailRevive revive(host, w.session.text, c.busted);
    w.flush();
    for (std::size_t i = 0; i < c.steps.size(); ++i) {
        for (const auto &[script, state] : c.steps[i].scripts)
            w.session.scripts[script] = state;
        const bool result = revive.update(host, c.steps[i].elapsed);
        w.flush();
        w.out(fmt("update %d %d -> %d", static_cast<int>(i), c.steps[i].elapsed, result ? 1 : 0));
        w.revive(revive, host);
        w.player();
        w.message();
        w.skip();
    }
    compare(c.name, w.rows);
}

void reviveUpdates() {
    auto died = repeat(repeat(repeat({{16, {}}}, 40, 9), 800, 3), 40, 4);
    reviveUpdate({"updDied", 500, false, true, 0, 0, 0, {}, false, died});
    reviveUpdate({"updDiedScript91", 500, false, false, 0, 0, 0, {{91, 2}}, false,
                  {{16, {}}, {16, {}}, {16, {{91, 0}}}, {16, {}}}});
    auto keep = repeat(repeat(repeat({{16, {}}, {16, {{90, 0}}}}, 40, 8), 2100, 1), 40, 4);
    reviveUpdate({"updBustedKeep", 500, false, false, 1, 300, 0, {{90, 2}}, true, keep});
    auto busted = repeat(repeat(repeat({{16, {}}}, 40, 8), 2100, 1), 40, 4);
    reviveUpdate({"updBustedPoor", 150, false, false, 0, 300, 0, {}, true, busted});
    reviveUpdate({"updBustedRich", 150, true, false, 0, 300, 0, {}, true, busted});
    reviveUpdate({"updScript17", 500, false, std::nullopt, 0, 0, 1, {{17, 2}}, false, {{16, {}}, {16, {}}, {16, {}}}});
}

// ---------------------------------------------------------------- ScriptManager::update
void failure(const char *name, std::uint32_t flags, std::int32_t missionState, bool unknown424) {
    World w;
    w.session.flags = flags;
    w.session.unknown424 = unknown424;
    auto fields = w.session.missionObject.fields();
    fields.state = missionState;
    w.session.missionObject.setFields(fields);
    RetailWorldReviveHost reviveHost(w.owners);
    RetailWorldMissionManagerHost host(w.owners, reviveHost);
    RetailMissionManager manager;
    manager.update(w.session.missionObject, w.session.host, host, 33);
    w.flush();
    const auto after = w.session.missionObject.fields();
    w.out(fmt("= failure %d", manager.failure()));
    w.out(fmt("= shake %g", double(w.session.shake)));
    w.anim("character", w.objects.character);
    w.out(fmt("= mission state=%d id=%d", after.state, after.currentMissionId));
    compare(name, w.rows);
    require(w.session.rewinds == 0, std::string(name) + ": rewindRunningScripts on the failure frame");
    // The next frame: s_failure set, ScriptManager::rewindRunningScripts 0x33ec05 and s_failure = 0.
    manager.update(w.session.missionObject, w.session.host, host, 33);
    require(w.session.rewinds == 1 && manager.failure() == 0, std::string(name) + ": the frame after failure");
}

// ScriptManager::update 0x33f666..0x33f69c: the +0x28 intro AnimObject, then the +0x40 Revive (as
// RetailMissionManager::update ends).
void tailFrame(RetailWorldMissionManagerHost &host, std::int32_t elapsed) {
    if (host.introAnimation() != -1 && !host.introAnimationOver())
        host.updateIntroAnimation(elapsed);
    host.updateRevive(elapsed);
}

void tail() {
    World w;
    w.session.words.cash = 500;
    w.session.scripts = {{17, 2}};
    w.objects.intro.animation = 20;
    RetailWorldReviveHost reviveHost(w.owners);
    RetailWorldMissionManagerHost host(w.owners, reviveHost);
    host.respawnFromBustedOrDie(false);
    w.flush();
    w.out(fmt("= revive %d", host.revive() ? 1 : 0));
    for (int i = 0; i < 4; ++i) {
        tailFrame(host, 16);
        w.flush();
        w.out(fmt("tail %d", i));
        w.anim("intro", w.objects.intro);
        w.out(fmt("= revive %d", host.revive() ? 1 : 0));
        require(reviveHost.constructed() == (host.revive() != nullptr), "tail: Revive parts outlive SafeDelete");
        w.player();
    }
    host.respawnFromBustedOrDie(false);
    host.respawnFromBustedOrDie(true);
    w.flush();
    w.out("= respawn twice");
    w.revive(*host.revive(), reviveHost);
    w.player();
    compare("tail", w.rows);
}

// ScriptManager +0x40 (moved from the K29 test, OG-259): this host owns the slot; the K29
// RetailWorldScriptManagerHost::updateRevive reaches it through RetailScriptManagerMissionFlow.
void reviveSlot() {
    World w;
    w.session.words.cash = 500;
    w.session.context = 1;
    RetailWorldReviveHost reviveHost(w.owners);
    RetailWorldMissionManagerHost host(w.owners, reviveHost);
    RetailScriptManagerMissionFlow &slot = host;
    require(!slot.updateRevive(16) && w.log.empty() && !reviveHost.constructed(), "+0x40 empty: nothing");
    host.respawnFromBustedOrDie(false);
    w.log.clear();
    w.session.scripts[17] = 2;
    require(!slot.updateRevive(16) && host.revive() && host.revive()->state == 4 && w.log.empty(),
            "Revive state 2 -> 4 keeps the Revive");
    require(slot.updateRevive(16) && !host.revive() && !reviveHost.constructed(),
            "Revive state 4 returns true and is deleted with its AnimObjects and Cash");
    require(w.session.words.cash == 0 && w.session.armor[1] == 0 && w.log == Log{"lockAllWeapons"},
            "Revive::update's K31 effects (setPlayerCash 0, lockAllWeapons, clearContextArmor)");
    require(!slot.updateRevive(16), "the deleted Revive is not updated again");
}

// ---------------------------------------------------------------- OG-266: the pushState<GS*> hook
// Recording GSFailure / GSBustedMenu hosts (the state bodies are OG-256's, tests/retail_gs_failure.cpp); here
// only the ownership of the K31 push hook over the application StateMachine is checked.
struct FailureHost final : RetailGSFailureHost {
    Log &log;
    bool throwAtClear = false;
    explicit FailureHost(Log &log) : log(log) {}
    void row(const char *name) { log.push_back(std::string("GSFailure ") + name); }
    void clearTouchScreen() override {
        row("clearTouchScreen");
        if (throwAtClear)
            throw std::logic_error("test: GSFailure::ctor throws");
    }
    void hideHud() override { row("hideHud"); }
    void showHud() override { row("showHud"); }
    void pauseScripts() override { row("pauseScripts"); }
    void resumeScripts() override { row("resumeScripts"); }
    void createAnimation() override { row("createAnimation"); }
    void setAnimationSprite() override { row("setAnimationSprite"); }
    void setAnimationPosition(float, float, float) override { row("setAnimationPosition"); }
    void setAnimation(std::int32_t id, std::int32_t) override { log.push_back(fmt("GSFailure setAnimation %d", id)); }
    bool animationOver() override { return row("animationOver"), true; }
    void updateAnimation(std::int32_t) override { row("updateAnimation"); }
    void drawAnimation() override { row("drawAnimation"); }
    void deleteAnimation() override { row("deleteAnimation"); }
    void setCameraTouchScreenInputs(bool) override { row("setCameraTouchScreenInputs"); }
    void cameraFollowVehicle() override { row("cameraFollowVehicle"); }
    void cameraFollowPlayer() override { row("cameraFollowPlayer"); }
    std::int32_t missionState() override { return row("missionState"), 5; }
    void missionIdle() override { row("missionIdle"); }
    void missionFail() override { row("missionFail"); }
    std::int32_t missionFailureCause() override { return row("missionFailureCause"), 0; }
    std::int32_t failureCause() override { return row("failureCause"), 0; }
    bool screenPressed() override { return row("screenPressed"), false; }
    std::int32_t scriptState(std::int32_t) override { return row("scriptState"), 0; }
    void startScript(std::int32_t) override { row("startScript"); }
    void respawnFromBustedOrDie(bool) override { row("respawnFromBustedOrDie"); }
    RetailFailureCutsceneStatics &cutscenes() override { throw std::logic_error("test: cutscenes"); }
    void beginCutsceneSound() override { row("beginCutsceneSound"); }
    void endCutsceneSound() override { row("endCutsceneSound"); }
    void stopSound(std::int32_t, std::int32_t, std::int32_t) override { row("stopSound"); }
    void playPriorityAudio(std::int32_t id, bool) override { log.push_back(fmt("GSFailure playPriorityAudio %d", id)); }
    bool playerDead() override { return row("playerDead"), false; }
    bool playerArrested() override { return row("playerArrested"), false; }
    std::uint32_t playerFlags240() override { return row("playerFlags240"), 0; }
    bool playerHasVehicle() override { return row("playerHasVehicle"), false; }
    void respawnPlayer() override { row("respawnPlayer"); }
    void stopPlayer() override { row("stopPlayer"); }
    void minimapFollowPlayer() override { row("minimapFollowPlayer"); }
    void unlockControls() override { row("unlockControls"); }
    void recordNbArrests() override { row("recordNbArrests"); }
    bool achievementCompleted(std::int32_t) override { return row("achievementCompleted"), false; }
    RetailLevelObject *firstGameObject() override { return row("firstGameObject"), nullptr; }
    RetailLevelObject *nextGameObject(RetailLevelObject &) override { return nullptr; }
    std::uint32_t gameObjectFlags(RetailLevelObject &) override { return 0; }
    void despawn(RetailLevelObject &) override { row("despawn"); }
    std::array<std::int32_t, 2> screenDimensions() override { return {480, 320}; }
    void bindVideoDriver() override { row("bindVideoDriver"); }
    void drawRectangle(std::uint32_t, std::int32_t, std::int32_t) override { row("drawRectangle"); }
    void setText(std::int32_t slot, std::int32_t id) override { log.push_back(fmt("GSFailure setText %d %d", slot, id)); }
    void popApplicationState() override { row("popApplicationState"); }
};

struct BustedMenuHost final : RetailGSBustedMenuHost {
    Log &log;
    explicit BustedMenuHost(Log &log) : log(log) {}
    void row(const char *name) { log.push_back(std::string("GSBustedMenu ") + name); }
    void clearTouchScreen() override { row("clearTouchScreen"); }
    void pauseScripts() override { row("pauseScripts"); }
    void resumeScripts() override { row("resumeScripts"); }
    void hideHud() override { row("hideHud"); }
    void showHud() override { row("showHud"); }
    std::int32_t menuDepth() override { return row("menuDepth"), 1; }
    void hideMenuTexts() override { row("hideMenuTexts"); }
    void showMenuTexts() override { row("showMenuTexts"); }
    void setBribeDialog(std::int32_t, std::int32_t) override { row("setBribeDialog"); }
    void pushMenu(const char *name, bool) override { log.push_back(std::string("GSBustedMenu pushMenu ") + name); }
    bool bribeConfirmed() override { return row("bribeConfirmed"), false; }
    std::int32_t keepWeaponsWhenBustedCost() override { return row("keepWeaponsWhenBustedCost"), 7; }
    void lockAllWeapons() override { row("lockAllWeapons"); }
    void playSound(std::int32_t) override { row("playSound"); }
    void subPlayerCash(std::int32_t) override { row("subPlayerCash"); }
    void clearPlayerContextArmor() override { row("clearPlayerContextArmor"); }
    void popApplicationState() override { row("popApplicationState"); }
};

struct Probe final : StateBase {
    int *pauses, *dtors;
    bool throwPause = false;
    Probe(int *p, int *d) : pauses(p), dtors(d) {}
    void pause(const StateMachine *) override {
        ++*pauses;
        if (throwPause)
            throw std::logic_error("test: the state below refuses the pause");
    }
    void dtor(const StateMachine *) override { ++*dtors; }
};

void stateHook() {
    Log log;
    FailureHost failureHost(log);
    BustedMenuHost bustedHost(log);
    StateMachine sm;
    int pauses = 0, dtors = 0;
    auto *probe = new Probe(&pauses, &dtors);
    sm._pushState(probe);
    {   // pushState<GSFailure> 0x33e775: the state below pauses, then GSFailure::ctor; the machine owns it.
        RetailWorldMissionFlowStateMachine machine(sm, failureHost, bustedHost);
        require(&machine.machine() == &sm, "the K31 pushes use the application StateMachine");
        machine.pushFailure();
        auto *failure = machine.failureState();
        require(pauses == 1 && failure && failure->entered() && failure->timer() == 1000 && failure->hasAnimation(),
                "pushFailure: GSFailure pushed above the paused state, entered, recorded");
        require(log.front() == "GSFailure clearTouchScreen" && log.back() == "GSFailure playPriorityAudio 22",
                "pushFailure ran GSFailure::ctor (the default branch: SetAnim 5, playPriorityAudio 22)");
        requireThrows([&] { machine.pushFailure(); }, "pushState<GSFailure> 0x33e775 while this owner's GSFailure",
                      "a second pushFailure");
        log.clear();
        sm.popState();
        require(!machine.failureState() && dtors == 0 &&
                    log == Log{"GSFailure setText 4 -1", "GSFailure setText 5 -1", "GSFailure setText 6 -1",
                               "GSFailure deleteAnimation", "GSFailure showHud", "GSFailure resumeScripts",
                               "GSFailure unlockControls", "GSFailure stopPlayer"},
                "popState: GSFailure::dtor, ~GSFailure clears the record");
        // pushState<GSBustedMenu> 0x338bc9.
        log.clear();
        machine.pushBustedMenu();
        auto *busted = machine.bustedMenuState();
        require(pauses == 2 && busted && busted->entered() && busted->cost() == 7 && busted->depth() == 1 &&
                    log.back() == "GSBustedMenu pushMenu CopBribe",
                "pushBustedMenu: GSBustedMenu pushed, entered, recorded");
        requireThrows([&] { machine.pushBustedMenu(); }, "pushState<GSBustedMenu> 0x338bc9 while",
                      "a second pushBustedMenu");
        sm.popState();
        require(!machine.bustedMenuState(), "popState: ~GSBustedMenu clears the record");
        // A ctor exception: the state stays pushed, owned by the machine, and recorded.
        failureHost.throwAtClear = true;
        requireThrows([&] { machine.pushFailure(); }, "test: GSFailure::ctor throws", "a throwing GSFailure::ctor");
        require(machine.failureState() && machine.failureState()->entered() && pauses == 3,
                "a GSFailure whose ctor threw is pushed and recorded");
        failureHost.throwAtClear = false;
        sm.popState();
        require(!machine.failureState(), "the thrown GSFailure is popped and its record cleared");
        // A refused push (the state below's pause throws): the state is deleted, nothing recorded.
        probe->throwPause = true;
        requireThrows([&] { machine.pushFailure(); }, "refuses the pause", "a refused pushFailure");
        requireThrows([&] { machine.pushBustedMenu(); }, "refuses the pause", "a refused pushBustedMenu");
        require(!machine.failureState() && !machine.bustedMenuState(), "a refused push records nothing");
        probe->throwPause = false;
        // The record outlives the hook (the state's destructor callback holds it).
        machine.pushFailure();
    }
    sm.popState(); // ~GSFailure after its hook object is gone
    sm.popState();
    require(dtors == 1, "only the probe state is left below the K31 states");

    {   // ScriptManager::update's s_failure block through the production hook: its last statement pushes GSFailure.
        World w;
        StateMachine app;
        RetailWorldMissionFlowStateMachine machine(app, failureHost, bustedHost);
        RetailWorldMissionFlowOwners owners{w.session, w.menu, w.objects, machine, w.sprite, [] {
                                                return std::array<std::int32_t, 2>{480, 320};
                                            }};
        RetailWorldReviveHost reviveHost(owners);
        RetailWorldMissionManagerHost host(owners, reviveHost);
        log.clear();
        host.enterFailure();
        require(machine.failureState() && machine.failureState()->entered() && w.objects.character.animation == -1 &&
                    w.log.front() == "popAll 0" && log.front() == "GSFailure clearTouchScreen",
                "enterFailure: the block, then pushState<GSFailure> runs GSFailure::ctor");
        app.popState();
        require(!machine.failureState(), "the pushed GSFailure pops");
    }
    {   // OG-327: from a cinematic state the block's setState(0) runs on the K29 owner first, then popAll.
        World w;
        StateMachine app;
        RetailWorldMissionFlowStateMachine machine(app, failureHost, bustedHost);
        RetailWorldMissionFlowOwners owners{w.session, w.menu, w.objects, machine, w.sprite, [] {
                                                return std::array<std::int32_t, 2>{480, 320};
                                            }};
        RetailWorldReviveHost reviveHost(owners);
        RetailWorldMissionManagerHost host(owners, reviveHost);
        w.session.cinematic = 5;
        host.enterFailure();
        require(w.log.size() > 1 && w.log[0] == "setState 0" && w.log[1] == "popAll 0" && w.session.cinematic == 0 &&
                    machine.failureState(),
                "enterFailure in a cinematic: ScriptManager::setState(0) 0x33f1ed on the K29 owner, then popAll");
        app.popState();
        require(!machine.failureState(), "the pushed GSFailure pops");
    }
}

// ---------------------------------------------------------------- the explicit-throw boundaries
void boundaries() {
    // The production setup objects are the K29 host's (tests/world_host_script_manager.cpp checks the adapter
    // over a real K29 host); without the K29 host every read throws, naming the object.
    RetailWorldScriptManagerSetupObjects setup{std::function<RetailWorldScriptManagerHost &()>{}};
    requireThrows([&] { (void)setup.skipButton(); }, "ScriptManager +0x48 (skip VirtualButton)", "skipButton");
    requireThrows([&] { (void)setup.introAnimation(); }, "ScriptManager +0x28 (intro AnimObject)", "introAnimation");
    requireThrows([&] { (void)setup.introSprite(); }, "ScriptManager +0x1c (intro ASprite)", "introSprite");
    requireThrows([&] { (void)setup.characterAnimation(); }, "ScriptManager +0x38", "characterAnimation");
    {   // Revive host calls without the ScriptManager +0x40 Revive.
        World w;
        RetailWorldReviveHost host(w.owners);
        requireThrows([&] { (void)host.cash(); }, "Cash::GetCash 0x3279f5", "cash before construct");
        requireThrows([&] { host.setAnimation(RetailReviveHost::cashLost, 12); }, "AnimObject::SetAnim 0x3493d9",
                      "setAnimation before construct");
        host.construct();
        host.release();
        requireThrows([&] { host.placeCash(); }, "Cash::AlignLeft 0x327a4d", "placeCash after release");
    }
    {   // findScript NULL: the original dereferences it.
        World w;
        w.session.scriptCount = 0;
        RetailWorldReviveHost host(w.owners);
        requireThrows([&] { (void)host.scriptState(17); }, "findScript(17) 0x33d021", "scriptState of a NULL Script");
    }
    {   // AnimObject::IsAnimOver of the intro AnimObject without its ASprite.
        World w;
        w.objects.sprite = nullptr;
        RetailWorldReviveHost reviveHost(w.owners);
        RetailWorldMissionManagerHost host(w.owners, reviveHost);
        requireThrows([&] { (void)host.introAnimationOver(); }, "IsAnimOver 0x349445", "introAnimationOver");
    }
    {   // OG-266: the intro IsAnimOver is the K29 one: animation -1 reads the record before the animation table
        // (the parts table's parts[n - 2] y; a count <= 0 is not over, a sprite without the table throws).
        World w;
        RetailWorldReviveHost reviveHost(w.owners);
        RetailWorldMissionManagerHost host(w.owners, reviveHost);
        w.objects.intro.animation = -1;
        requireThrows([&] { (void)host.introAnimationOver(); }, "on animation -1 reads before the parts table",
                      "introAnimationOver of animation -1 without the parts table");
        w.sprite.parts.resize(2);
        w.sprite.parts[0].y = 0;
        require(!host.introAnimationOver(), "introAnimationOver of animation -1 with a frame count of 0");
        w.sprite.parts[0].y = 3;
        requireThrows([&] { (void)host.introAnimationOver(); }, "reads animation frames the -1 record selects",
                      "introAnimationOver of animation -1 with frames");
    }
    {   // A Revive constructor that throws leaves no Revive and no parts behind.
        World w;
        w.session.throwPlayer = true;
        RetailWorldReviveHost reviveHost(w.owners);
        RetailWorldMissionManagerHost host(w.owners, reviveHost);
        requireThrows([&] { host.respawnFromBustedOrDie(false); }, "PlayerTest +0x1a4", "respawn without a Player");
        require(!host.revive() && !reviveHost.constructed(), "respawn left a partial Revive");
    }
}
} // namespace

// OG-757: ScriptManager::unload 0x33fcb0 (the quit to the main menu) leaves the application ScriptManager's +0x40 Revive, so
// the next game's update goes on with it: after a quit at any frame of the police bill the weapons and the armour still go.
void reviveOverQuit() {
    const auto frames = [](std::optional<int> quitAfter) {
        RetailScriptManagerTutorialsWord application; // RetailApplication's
        RetailScriptManagerKept &kept = *application.kept();
        std::vector<std::string> rows;
        std::optional<World> game;
        std::optional<RetailWorldReviveHost> parts;
        std::optional<RetailWorldMissionManagerHost> host;
        const auto start = [&] {
            host.reset();
            parts.reset();
            game.emplace();
            game->session.words.cash = 500;
            parts.emplace(game->owners);
            host.emplace(game->owners, *parts);
        };
        start();
        host->respawnFromBustedOrDie(true);
        game->log.clear();
        for (int i = 0; i < 400 && host->revive(); ++i) {
            if (quitAfter == i) {
                kept.revive = host->takeRevive();
                require(kept.revive && !host->revive() && !parts->constructed(), "OG-757: the quit takes the Revive");
                start();
                host->restoreRevive(*kept.revive, game->session.text);
                kept = {};
            }
            host->updateRevive(16);
            game->flush();
            if (host->revive())
                game->revive(*host->revive(), *parts);
            else
                game->out(fmt("= ended, armor=%d", game->session.armor[0]));
            rows.insert(rows.end(), game->rows.begin(), game->rows.end());
            game->rows.clear();
        }
        return rows;
    };
    const auto whole = frames(std::nullopt);
    require(whole.size() > 100 && whole[whole.size() - 2] == "lockAllWeapons" && whole.back() == "= ended, armor=0",
            "OG-757: the bill of an arrest ends with the weapons and the armour gone");
    for (const int quitAfter : {0, 1, 5, 60})
        require(frames(quitAfter) == whole, "OG-757: a quit to the main menu changes the Revive's course");
    ++checkedSections;
}

int main() {
    try {
        reviveOverQuit();
        rewardConstructor();
        rewardUpdates();
        reviveConstructor();
        reviveUpdates();
        failure("failDead", 0x4000, 2, false);
        failure("failMission", 0x6000, 6, false);
        failure("failBusted", 0, 2, true);
        tail();
        reviveSlot();
        stateHook();
        boundaries();
        std::cout << "world_host_mission_flow: " << checkedSections << " oracle sections match\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "world_host_mission_flow: " << e.what() << '\n';
        return 1;
    }
}
