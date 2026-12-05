// OG-256: the GSFailure and GSBustedMenu application states (retail_gs_failure.h, retail_gs_busted_menu.h)
// over the native StateMachine (OG-249), compared with the original execution of
// port/build/reviews/OG-256/og256_oracle.py (retail_gs_failure_original.inc): pushState<GSFailure> /
// pushState<GSBustedMenu> over a state below, every GSFailure::ctor branch, GSFailure::update (the timer,
// the AnimObject, the acknowledgement: failure cutscenes, respawn, despawn loop, camera, popState),
// GSFailure::draw2d (overlay alpha / colour, captions, the blinking prompt), GSFailure::dtor with and
// without the AnimObject, GSBustedMenu::update (menu above, paid, refused), the constructors' fields and
// every other vtable slot (isKindOf, isDrawable, draw, draw2d, pause, resume, sleep, wakeup).
#include "retail_gs_busted_menu.h"
#include "retail_gs_failure.h"
#include "world_host_script_game.h"

#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
struct Row {
    const char *section;
    const char *line;
};
const Row originalRows[] = {
#include "retail_gs_failure_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

std::string format(const char *pattern, long long a = 0, long long b = 0, long long c = 0, long long d = 0) {
    char text[256];
    std::snprintf(text, sizeof text, pattern, a, b, c, d);
    return text;
}

std::set<std::string> compared;

// The original rows of a section, without the allocator lines (operator new / delete: native allocation
// sizes differ; the state objects' lifetimes are checked through their destructors).
std::vector<std::string> original(const std::string &section) {
    std::vector<std::string> out;
    bool found = false;
    for (const auto &row : originalRows) {
        if (section != row.section)
            continue;
        found = true;
        const std::string line = row.line;
        if (line.rfind("operator new", 0) == 0 || line.rfind("operator delete", 0) == 0)
            continue;
        out.push_back(line);
    }
    require(found, "No original rows for section \"" + section + "\".");
    return out;
}

std::string join(const std::vector<std::string> &lines) {
    std::string text;
    for (const auto &line : lines)
        text += "\n    " + line;
    return text;
}

void compare(const std::string &section, const std::vector<std::string> &native) {
    const auto expected = original(section);
    require(native == expected, "Section \"" + section + "\" differs from the original.\n  original:" +
                                    join(expected) + "\n  native:" + join(native));
    compared.insert(section);
}

struct Trace {
    std::vector<std::string> lines;
    std::vector<std::string> live; // the states that ran ctor and were not destroyed, bottom first
    void operator()(const std::string &line) { lines.push_back(line); }
    void leave(const std::string &name) {
        for (auto it = live.end(); it != live.begin();) {
            --it;
            if (*it == name) {
                live.erase(it);
                return;
            }
        }
        throw std::logic_error("A state left the stack twice.");
    }
    std::string stack() const {
        std::string text = "= stack [";
        for (std::size_t i = 0; i < live.size(); ++i)
            text += (i ? "," : "") + live[i];
        return text + "]";
    }
    std::vector<std::string> take() { return std::exchange(lines, {}); }
};

struct Below final : StateBase { // the state under the pushed one
    Trace &t;
    explicit Below(Trace &trace) : t(trace) {}
    ~Below() override { t.leave("B"); }
    void ctor(const StateMachine *) override { t.live.push_back("B"); }
    void dtor(const StateMachine *) override { t("B dtor"); }
    void pause(const StateMachine *) override { t("B pause"); }
    void resume(const StateMachine *) override { t("B resume"); }
};

// ---------------------------------------------------------------- GSFailure host
struct FailureConfig {
    std::int32_t missionState = 4, missionCause = 0, depth = 0;
    bool dead = false, arrested = false, press = false, minimap = true, vehicle = false;
    std::uint32_t flags240 = 0;
    bool die = false, busted = false, missionFailed = false;
    std::map<std::int32_t, std::int32_t> scripts, achievements;
    std::vector<std::uint32_t> objects;
    std::vector<std::int32_t> causes{0};
    std::vector<bool> animOver{false};
};

struct FailureHost final : RetailGSFailureHost {
    Trace &t;
    FailureConfig c;
    RetailFailureCutsceneStatics seen;
    bool animation = false;
    std::string minimapFollowed = "0x5a5a5a5a";
    std::vector<char> objectStorage;
    FailureHost(Trace &trace, FailureConfig config) : t(trace), c(std::move(config)) {
        seen.die = c.die;
        seen.busted = c.busted;
        seen.missionFailed = c.missionFailed;
        objectStorage.resize(c.objects.size() + 1);
    }
    template <class T> static T next(std::vector<T> &values) {
        const T value = values.front();
        if (values.size() > 1)
            values.erase(values.begin());
        return value;
    }
    RetailLevelObject *object(std::size_t i) {
        return i < c.objects.size() ? reinterpret_cast<RetailLevelObject *>(&objectStorage[i]) : nullptr;
    }
    std::size_t index(RetailLevelObject &o) { return static_cast<std::size_t>(reinterpret_cast<char *>(&o) - &objectStorage[0]); }
    void requireAnimation() { require(animation, "AnimObject call without the +4 AnimObject"); }

    void clearTouchScreen() override { t("TouchScreenBase::clear"); }
    void hideHud() override { t("CHudManager::hide"); }
    void showHud() override { t("CHudManager::show"); }
    void pauseScripts() override { t("ScriptManager::pause"); }
    void resumeScripts() override { t("ScriptManager::resume"); }
    void createAnimation() override {
        require(!animation, "a second AnimObject");
        animation = true;
        t("AnimObject::AnimObject");
    }
    void setAnimationSprite() override {
        requireAnimation();
        t("ScriptManager::getCinematicsHudSprite");
    }
    void setAnimationPosition(float x, float y, float z) override {
        requireAnimation();
        char text[96];
        std::snprintf(text, sizeof text, "AnimObject::SetPosition(%g, %g, %g)", x, y, z);
        t(text);
    }
    void setAnimation(std::int32_t id, std::int32_t flags) override {
        requireAnimation();
        t(format("AnimObject::SetAnim(%lld, %lld)", id, flags));
    }
    bool animationOver() override {
        requireAnimation();
        const bool over = next(c.animOver);
        t(format("AnimObject::IsAnimOver = %lld", over));
        return over;
    }
    void updateAnimation(std::int32_t elapsed) override {
        requireAnimation();
        t(format("AnimObject::Update(%lld)", elapsed));
    }
    void drawAnimation() override {
        requireAnimation();
        t("AnimObject::Draw");
    }
    void deleteAnimation() override {
        requireAnimation();
        animation = false;
        t("AnimObject::~AnimObject");
    }
    void setCameraTouchScreenInputs(bool enabled) override {
        t(format("CameraManager::setTouchScreenInputs(%lld)", enabled));
    }
    void cameraFollowVehicle() override {
        t(std::string("PlayerTest::getVehicle = ") + (c.vehicle ? "vehicle" : "NULL"));
        t(std::string("CameraManager::enterMode(2, ") + (c.vehicle ? "vehicle" : "NULL") + ", 0, 0)");
    }
    void cameraFollowPlayer() override { t("CameraManager::enterMode(0, player+4, 0, 0)"); }
    std::int32_t missionState() override {
        t("ScriptManager::getMission");
        t(format("Mission::getState = %lld", c.missionState));
        return c.missionState;
    }
    void missionIdle() override { t("ScriptManager::missionIdle"); }
    void missionFail() override { t("ScriptManager::missionFail"); }
    std::int32_t missionFailureCause() override {
        t("ScriptManager::getMission");
        t(format("Mission::failureCause = %lld", c.missionCause));
        return c.missionCause;
    }
    std::int32_t failureCause() override {
        const auto cause = next(c.causes);
        t(format("ScriptManager::getFailureCause = %lld", cause));
        return cause;
    }
    bool screenPressed() override {
        t(format("ScriptManager::checkScreenPress = %lld", c.press));
        return c.press;
    }
    std::int32_t scriptState(std::int32_t id) override {
        t(format("ScriptManager::findScript(%lld)", id));
        const auto it = c.scripts.find(id);
        const std::int32_t state = it == c.scripts.end() ? 0 : it->second;
        t(format("Script::getState = %lld", state));
        return state;
    }
    void startScript(std::int32_t id) override {
        t(format("ScriptManager::findScript(%lld)", id));
        t(format("Script(%lld)::setState(2, -1)", id));
    }
    void respawnFromBustedOrDie(bool busted) override {
        t(format("ScriptManager::respawnFromBustedOrDie(%lld)", busted));
    }
    RetailFailureCutsceneStatics &cutscenes() override { return seen; }
    void beginCutsceneSound() override { t("SoundManager::beginCutscene"); }
    void endCutsceneSound() override { t("SoundManager::endCutscene"); }
    void stopSound(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) override {
        t(format("SoundManager::stop(%lld, %lld, %lld)", id, channel, fadeMs));
    }
    void playPriorityAudio(std::int32_t id, bool loop) override {
        t(format("SoundManager::playPriorityAudio(%lld, %lld)", id, loop));
    }
    bool playerDead() override {
        t(format("Character::isDead = %lld", c.dead));
        return c.dead;
    }
    bool playerArrested() override { return c.arrested; }
    std::uint32_t playerFlags240() override { return c.flags240; }
    bool playerHasVehicle() override {
        t(std::string("PlayerTest::getVehicle (LevelObject) = ") + (c.vehicle ? "vehicle" : "NULL"));
        return c.vehicle;
    }
    void respawnPlayer() override { t("PlayerTest::Respawn"); }
    void stopPlayer() override { t("PlayerTest::Stop"); }
    void minimapFollowPlayer() override {
        if (c.minimap)
            minimapFollowed = "player+4";
    }
    void unlockControls() override { t("CControlManager::unlock"); }
    void recordNbArrests() override { t("AchievementManager::recordNbArrests"); }
    bool achievementCompleted(std::int32_t id) override {
        const auto it = c.achievements.find(id);
        const bool done = it != c.achievements.end() && it->second;
        t(format("AchievementManager::IsAchievementCompleted(%lld) = %lld", id, done));
        return done;
    }
    RetailLevelObject *firstGameObject() override {
        t(c.objects.empty() ? std::string("GameObjectManager::GetFirst(0) = NULL")
                            : std::string("GameObjectManager::GetFirst(0) = object0"));
        return object(0);
    }
    RetailLevelObject *nextGameObject(RetailLevelObject &o) override { return object(index(o) + 1); }
    std::uint32_t gameObjectFlags(RetailLevelObject &o) override { return c.objects.at(index(o)); }
    void despawn(RetailLevelObject &o) override {
        t(format("GameObjectManager::despawn(object%lld)", static_cast<long long>(index(o))));
    }
    std::array<std::int32_t, 2> screenDimensions() override {
        t("Application::GetScreenDimensions = 480x320");
        return {480, 320};
    }
    void bindVideoDriver() override { t("device getVideoDriver"); }
    void drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) override {
        t(format("IVideoDriver::draw2DRectangle(0x%08llx, rect(0, 0, %lld, %lld), NULL)", color, width, height));
    }
    void setText(std::int32_t slot, std::int32_t id) override { t(format("MenuManager::setText(%lld, %lld)", slot, id)); }
    StateMachine *machine = nullptr;
    void popApplicationState() override {
        require(machine != nullptr, "popState without the application StateMachine");
        machine->popState();
    }
};

// ---------------------------------------------------------------- GSBustedMenu host
struct BustedHost final : RetailGSBustedMenuHost {
    Trace &t;
    std::int32_t depthValue = 3, cost = 1500;
    bool confirmed = false;
    std::array<std::int32_t, 2> contextArmor{77, 88};
    std::int32_t context = 1;
    bool soundFlag = false; // SoundManager +0x8c
    StateMachine *machine = nullptr;
    explicit BustedHost(Trace &trace) : t(trace) {}
    void clearTouchScreen() override { t("TouchScreenBase::clear"); }
    void pauseScripts() override { t("ScriptManager::pause"); }
    void resumeScripts() override { t("ScriptManager::resume"); }
    void hideHud() override { t("CHudManager::hide"); }
    void showHud() override { t("CHudManager::show"); }
    std::int32_t menuDepth() override {
        t(format("MenuManager::getDepth = %lld", depthValue));
        return depthValue;
    }
    void hideMenuTexts() override { t("MenuManager::hideTexts"); }
    void showMenuTexts() override { t("MenuManager::showTexts"); }
    void setBribeDialog(std::int32_t message, std::int32_t price) override {
        t("MenuManager::getState(CopBribe)");
        t(format("Menus::Dialog::SetMessage(0x%llx)", message));
        t(format("Menus::ConfirmPayment::SetPrice(%lld)", price));
    }
    void pushMenu(const char *name, bool silent) override {
        t(std::string("MenuManager::push(") + name + ", " + (silent ? "1" : "0") + ")");
    }
    bool bribeConfirmed() override {
        t("MenuManager::getState(CopBribe)");
        t(format("Menus::Confirm::Confirmed = %lld", confirmed));
        return confirmed;
    }
    std::int32_t keepWeaponsWhenBustedCost() override {
        t(format("WeaponManager::getKeepWeaponsWhenBustedCost = %lld", cost));
        return cost;
    }
    void lockAllWeapons() override { t("WeaponManager::lockAllWeapons"); }
    void playSound(std::int32_t id) override {
        soundFlag = true;
        t(format("SoundManager::playEx(%lld, pos NULL, loop 0, 1, 0, 1, 1, cb NULL) +0x8c=%lld", id, soundFlag));
        soundFlag = false;
    }
    void subPlayerCash(std::int32_t amount) override { t(format("PlayerTest::subCash(%lld)", amount)); }
    void clearPlayerContextArmor() override { contextArmor.at(static_cast<std::size_t>(context)) = 0; }
    void popApplicationState() override {
        require(machine != nullptr, "popState without the application StateMachine");
        machine->popState();
    }
};

// ---------------------------------------------------------------- pushes
RetailGSFailure &pushFailure(Trace &t, StateMachine &sm, FailureHost &host, const std::string &section,
                             bool &alive) {
    sm._pushState(new Below(t));
    t.take();
    host.machine = &sm;
    alive = true;
    auto &state = retailPushGSFailure(sm, host, [&t, &alive] {
        t("~GSFailure (deleting)");
        t.leave("GSFailure");
        alive = false;
    });
    require(state.entered(), "GSFailure::ctor ran");
    t.live.push_back("GSFailure");
    auto lines = t.take();
    lines.push_back(t.stack() + " +4 " + (state.hasAnimation() ? "AnimObject" : "0") +
                    format(" +8 %lld", state.timer()));
    compare(section, lines);
    return state;
}

RetailGSBustedMenu &pushBusted(Trace &t, StateMachine &sm, BustedHost &host, const std::string &section,
                               bool &alive) {
    sm._pushState(new Below(t));
    t.take();
    host.machine = &sm;
    alive = true;
    auto &state = retailPushGSBustedMenu(sm, host, [&t, &alive] {
        t("~GSBustedMenu (deleting)");
        t.leave("GSBustedMenu");
        alive = false;
    });
    require(state.entered(), "GSBustedMenu::ctor ran");
    t.live.push_back("GSBustedMenu");
    auto lines = t.take();
    lines.push_back(t.stack() + format(" +4 %lld +8 %lld", state.cost(), state.depth()));
    compare(section, lines);
    return state;
}

// ---------------------------------------------------------------- GSBustedMenu
void bustedCases() {
    struct Case {
        const char *title;
        std::int32_t depth, depthAfter, cost;
        bool confirmed;
    };
    const Case cases[] = {{"depth 4 (a menu above)", 3, 4, 1500, false},
                          {"depth 3 confirmed", 3, 3, 1500, true},
                          {"depth 2 refused", 3, 2, 1500, false},
                          {"cost -7 confirmed", 0, 0, -7, true}};
    for (const auto &c : cases) {
        Trace t;
        BustedHost host(t);
        host.depthValue = c.depth;
        host.cost = c.cost;
        host.confirmed = c.confirmed;
        bool alive = false;
        StateMachine sm;
        pushBusted(t, sm, host, std::string("pushState<GSBustedMenu> over B, ") + c.title, alive);
        host.depthValue = c.depthAfter;
        sm.update(16.0);
        auto lines = t.take();
        lines.push_back(t.stack() + format(" contextArmor %lld,%lld SoundManager+0x8c %lld", host.contextArmor[0],
                                           host.contextArmor[1], host.soundFlag));
        compare(std::string("GSBustedMenu::update, ") + c.title, lines);
        require(alive == (c.depthAfter > c.depth), "GSBustedMenu stays only while a menu is above it");
    }
}

std::vector<std::string> kindRows(StateBase &state) {
    std::vector<std::string> rows;
    for (const int kind : {0, 1, 3, 7})
        rows.push_back(format("%lld = %lld", kind, state.isKindOf(kind)));
    return rows;
}

std::vector<std::string> slotCalls(Trace &t, StateBase &state, StateMachine &sm, const std::string &slot) {
    if (slot == "draw")
        state.draw(&sm);
    else if (slot == "draw2d")
        state.draw2d(&sm);
    else if (slot == "pause")
        state.pause(&sm);
    else if (slot == "resume")
        state.resume(&sm);
    else if (slot == "sleep")
        state.sleep(&sm);
    else if (slot == "wakeup")
        state.wakeup(&sm);
    return {format("= %lld calls", static_cast<long long>(t.take().size()))};
}

void bustedStatic() {
    Trace t;
    BustedHost host(t);
    RetailGSBustedMenu state(host);
    StateMachine sm;
    require(state.cost() == 0, "native GSBustedMenu +4 starts at 0 (the original leaves operator new memory)");
    compare("GSBustedMenu()", {format("= +4 unwritten +8 %lld", state.depth())});
    compare("GSBustedMenu::isKindOf", kindRows(state));
    compare("GSBustedMenu::isDrawable", {format("= %lld", state.isDrawable())});
    for (const char *slot : {"draw", "draw2d", "pause", "resume", "sleep", "wakeup"})
        compare(std::string("GSBustedMenu::") + slot, slotCalls(t, state, sm, slot));
}

// ---------------------------------------------------------------- GSFailure
void failureStatic() {
    Trace t;
    FailureHost host(t, {});
    StateMachine sm;
    RetailGSFailure state(host);
    compare("GSFailure()", {format("= +4 %lld +8 %lld", state.hasAnimation(), state.timer())});
    compare("GSFailure::isKindOf", kindRows(state));
    compare("GSFailure::isDrawable", {format("= %lld", state.isDrawable())});
    for (const char *slot : {"draw", "pause", "resume", "sleep", "wakeup"})
        compare(std::string("GSFailure::") + slot, slotCalls(t, state, sm, slot));
    state.dtor(&sm);
    compare("GSFailure::dtor without AnimObject", t.take());
    // draw2d before ctor: the original dereferences the NULL +4 at AnimObject::Draw.
    bool threw = false;
    try {
        state.draw2d(&sm);
    } catch (const std::logic_error &e) {
        threw = std::string(e.what()).find("AnimObject::Draw 0x34950d") != std::string::npos;
    }
    require(threw, "GSFailure::draw2d without the AnimObject throws");
}

void failureCtor() {
    struct Case {
        const char *title;
        std::int32_t missionState;
        bool dead, arrested;
    };
    const Case cases[] = {{"mission state 5, dead", 5, true, false},
                          {"mission state 3, arrested", 3, false, true},
                          {"mission state 4, failed", 4, false, false},
                          {"mission state 5, dead and arrested", 5, true, true}};
    for (const auto &c : cases) {
        Trace t;
        FailureConfig config;
        config.missionState = c.missionState;
        config.dead = c.dead;
        config.arrested = c.arrested;
        FailureHost host(t, config);
        bool alive = false;
        StateMachine sm;
        pushFailure(t, sm, host, std::string("pushState<GSFailure> over B, ") + c.title, alive);
    }
}

void failureUpdate() {
    struct Case {
        const char *title;
        double ms;
        FailureConfig c;
    };
    std::vector<Case> cases;
    auto add = [&](const char *title, double ms, auto &&edit) {
        Case c{title, ms, {}};
        c.c.missionState = 4;
        edit(c.c);
        cases.push_back(std::move(c));
    };
    add("anim playing", 10.0, [](FailureConfig &c) { c.animOver = {false}; });
    add("anim playing, timer runs out", 1000.0, [](FailureConfig &c) { c.animOver = {false}; });
    add("anim over, timer left", 10.0, [](FailureConfig &c) { c.animOver = {true}; });
    add("anim over, 0.5 ms left truncates to 0", 999.5, [](FailureConfig &c) { c.animOver = {true}; });
    add("anim over, no press", 1500.25, [](FailureConfig &c) { c.animOver = {true}; });
    add("death acknowledged", 1000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = c.dead = true;
        c.scripts = {{17, 1}};
        c.achievements = {{3, 0}};
        c.objects = {0x80, 0x0, 0x81};
    });
    add("death acknowledged, cutscene seen, achievements 3 and 4", 2000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = c.dead = c.die = true;
        c.scripts = {{17, 2}};
        c.achievements = {{3, 1}, {4, 1}};
        c.minimap = false;
        c.flags240 = 0x400;
        c.vehicle = true;
    });
    add("death acknowledged, achievement 3 only", 2000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = c.dead = c.die = c.busted = true;
        c.achievements = {{3, 1}, {4, 0}};
        c.objects = {0x7f};
    });
    add("arrest acknowledged", 1000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = c.arrested = true;
        c.achievements = {{3, 1}, {4, 0}};
        c.flags240 = 0x400;
        c.vehicle = true;
    });
    add("arrest acknowledged, cutscene seen", 1000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = c.arrested = c.die = c.busted = true;
        c.achievements = {{3, 0}};
        c.minimap = false;
    });
    add("mission failure acknowledged", 1000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = true;
        c.flags240 = 0x400;
    });
    add("mission failure acknowledged, cutscenes seen", 1000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = c.die = c.busted = c.missionFailed = true;
        c.flags240 = 0x400;
        c.vehicle = true;
    });
    add("script 17 in state 2", 1000.0, [](FailureConfig &c) {
        c.animOver = {true};
        c.press = true;
        c.scripts = {{17, 2}};
    });
    for (auto &c : cases) {
        Trace t;
        FailureHost host(t, c.c);
        bool alive = false;
        StateMachine sm;
        auto &state = pushFailure(t, sm, host, std::string("pushState<GSFailure> over B, update ") + c.title, alive);
        sm.update(c.ms);
        auto lines = t.take();
        std::string extra = alive ? format("+8 %lld ", state.timer()) : std::string();
        extra += format("flags %lld%lld%lld minimap+0x44 ", host.seen.die, host.seen.busted, host.seen.missionFailed) +
                 (c.c.minimap ? host.minimapFollowed : std::string("-"));
        lines.push_back(t.stack() + " " + extra);
        compare(std::string("GSFailure::update ") + c.title, lines);
        require(!alive || host.animation, "the AnimObject lives while GSFailure does");
        require(alive || !host.animation, "GSFailure::dtor deletes the AnimObject");
    }
}

void failureDraw() {
    struct Case {
        const char *title;
        std::vector<std::int32_t> causes;
        bool over;
        std::int32_t missionCause, timer;
    };
    const Case cases[] = {
        {"cause 0, timer 500", {0}, false, 0, 500},
        {"cause 2, timer 500", {2, 2, 2}, true, 0, 500},
        {"cause 4, timer -1", {4, 4, 4}, true, 0, -1},
        {"cause 1, timer -1024", {1, 1, 1}, true, 7, -1024},
        {"cause 1, timer -512", {1, 1, 1}, true, -1, -512},
        {"cause 6, timer 1000", {6}, false, 0, 1000},
        {"cause 6, timer 2000", {6}, false, 0, 2000},
        {"cause 2, timer 999", {2, 2}, false, 0, 999},
        {"cause 6, timer 0", {6, 6, 6}, true, 0, 0},
        {"cause 6, timer -600", {6, 6, 6}, true, 0, -600},
        {"cause 2, timer 16777216", {2, 2}, false, 0, 16777216},
        {"cause 2, timer 33554431", {2, 2}, false, 0, 33554431},
    };
    for (const auto &c : cases) {
        Trace t;
        FailureConfig config;
        config.causes = c.causes;
        config.animOver = {c.over};
        config.missionCause = c.missionCause;
        FailureHost host(t, config);
        bool alive = false;
        StateMachine sm;
        // The original's timer word is written directly (+8 = timer); natively update(timestamp) sets it:
        // +8 = (int)(1000 - (1000 - timer)) for every case timer (exact in double).
        auto &state = pushFailure(t, sm, host, std::string("pushState<GSFailure> over B, draw2d ") + c.title, alive);
        host.c.animOver = {false};
        host.c.press = false;
        sm.update(1000.0 - static_cast<double>(c.timer));
        require(state.timer() == c.timer, "the draw2d timer setup");
        t.take();
        host.c.animOver = {c.over};
        state.draw2d(&sm);
        compare(std::string("GSFailure::draw2d ") + c.title, t.take());
    }
    // overlayAlpha / overlayColor over the whole timer range sample.
    require(RetailGSFailure::overlayAlpha(-5) == 0x80 && RetailGSFailure::overlayAlpha(0) == 0x80, "alpha at <= 0");
    require(RetailGSFailure::overlayAlpha(500) == 64 && RetailGSFailure::overlayAlpha(1000) == 0, "alpha fade");
    require(RetailGSFailure::overlayColor(64, true) == 0x40ff0000u &&
                RetailGSFailure::overlayColor(0x80, false) == 0x800000ffu,
            "overlay colours");
}

// Exceptions: an exception of the pause of the state below leaves nothing pushed and nothing leaked;
// an exception inside ctor leaves the state pushed and owned by the machine.
void refusals() {
    struct ThrowingPause final : StateBase {
        void pause(const StateMachine *) override { throw std::runtime_error("pause refused"); }
    };
    {
        Trace t;
        FailureHost host(t, {});
        StateMachine sm;
        sm._pushState(new ThrowingPause);
        bool released = false;
        bool threw = false;
        try {
            retailPushGSFailure(sm, host, [&] { released = true; });
        } catch (const std::runtime_error &) {
            threw = true;
        }
        require(threw && released && t.lines.empty(), "a refused pushState<GSFailure> deletes the state");
    }
    {
        Trace t;
        BustedHost host(t);
        StateMachine sm;
        sm._pushState(new ThrowingPause);
        bool released = false;
        bool threw = false;
        try {
            retailPushGSBustedMenu(sm, host, [&] { released = true; });
        } catch (const std::runtime_error &) {
            threw = true;
        }
        require(threw && released && t.lines.empty(), "a refused pushState<GSBustedMenu> deletes the state");
    }
    {
        struct Refusing final : RetailGSBustedMenuHost {
            void clearTouchScreen() override {}
            void pauseScripts() override {}
            void resumeScripts() override {}
            void hideHud() override {}
            void showHud() override {}
            std::int32_t menuDepth() override { return 0; }
            void hideMenuTexts() override {
                throw std::logic_error("unbound host: MenuManager::hideTexts 0x2e4185");
            }
            void showMenuTexts() override {}
            void setBribeDialog(std::int32_t, std::int32_t) override {}
            void pushMenu(const char *, bool) override {}
            bool bribeConfirmed() override { return false; }
            std::int32_t keepWeaponsWhenBustedCost() override { return 0; }
            void lockAllWeapons() override {}
            void playSound(std::int32_t) override {}
            void subPlayerCash(std::int32_t) override {}
            void clearPlayerContextArmor() override {}
            void popApplicationState() override {}
        } host;
        bool released = false;
        {
            StateMachine sm;
            bool threw = false;
            try {
                retailPushGSBustedMenu(sm, host, [&] { released = true; });
            } catch (const std::logic_error &) {
                threw = true;
            }
            require(threw && !released, "a ctor exception leaves GSBustedMenu pushed (owned by the machine)");
        }
        require(released, "~StateMachine deletes the pushed GSBustedMenu");
    }
}

void allCompared() {
    for (const auto &row : originalRows)
        require(compared.count(row.section) == 1, std::string("Original section not compared: ") + row.section);
}
} // namespace

int main() {
    try {
        bustedCases();
        bustedStatic();
        failureStatic();
        failureCtor();
        failureUpdate();
        failureDraw();
        refusals();
        allCompared();
        std::cout << "retail_gs_failure_test passed (" << compared.size() << " sections)\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_gs_failure_test failed: " << error.what() << '\n';
        return 1;
    }
}
