// OG-249: the application StateMachine (the decompiled ai/StateMachine.cpp) and the GSLoading / GS3DStuff
// states (retail_state_machine.h, STATE_MACHINE.md).
//
//   retail_state_machine_test                    compares the native StateMachine over recording states,
//                                                RetailGSLoading and RetailGS3DStuff with the original
//                                                execution of port/build/reviews/OG-249/og249_state_machine.py
//                                                (retail_state_machine_original.inc), and checks the
//                                                pushState<GS*Menu> refusals.
//   retail_state_machine_test --assets <dir>     also reads ./splash.bsprite (m_background) and checks
//                                                that every progress frame GSLoading::draw paints exists.
#include "retail_state_machine.h"

#include "filesystem.h"

#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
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
#include "retail_state_machine_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

template <class F> std::string rejection(F &&f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}

std::string format(const char *pattern, long long a = 0, long long b = 0, long long c = 0, long long d = 0) {
    char text[256];
    std::snprintf(text, sizeof text, pattern, a, b, c, d);
    return text;
}

// The original rows of a section, without the lines no native code path can observe: the allocator
// (operator new / delete: native allocation sizes differ, the state objects' lifetimes are checked
// through the destructors), the entry markers of functions whose first callee is logged, and the
// SoundManager / PlayerTest getters (the bracketed +0x8c store is K12's RetailWorldSound::playBracketed).
std::vector<std::string> original(const std::string &section) {
    std::vector<std::string> out;
    bool found = false;
    for (const auto &row : originalRows) {
        if (section != row.section)
            continue;
        found = true;
        const std::string line = row.line;
        if (line.rfind("operator new", 0) == 0 || line.rfind("operator delete", 0) == 0 ||
            line == "GSLoading::ctor" || line == "GSLoading::dtor" || line == "GS3DStuff::ctor" ||
            line == "GS3DStuff::GS3DStuff" || line == "~GS3DStuff (deleting)" || line == "SoundManager::getInstance" ||
            line == "PlayerTest::GetPlayer" || line.rfind("= SoundManager+0x8c", 0) == 0)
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
}

// ---- the trace and the stack view (the states that ran ctor and were not destroyed, in push order;
// _pushState pushes before ctor, popState / _switchState destroy before the pop)
struct Trace {
    std::vector<std::string> lines;
    std::vector<std::pair<const void *, std::string>> live;
    void operator()(const std::string &line) { lines.push_back(line); }
    void enter(const void *p, const std::string &name) {
        for (const auto &entry : live)
            if (entry.first == p)
                return;
        live.emplace_back(p, name);
    }
    void leave(const void *p) {
        for (auto it = live.begin(); it != live.end(); ++it)
            if (it->first == p) {
                live.erase(it);
                return;
            }
        throw std::logic_error("A state left the stack twice.");
    }
    std::string stack() const {
        std::string text = "= stack [";
        for (std::size_t i = 0; i < live.size(); ++i)
            text += (i ? "," : "") + live[i].second;
        return text + "]";
    }
    std::vector<std::string> take() { return std::exchange(lines, {}); }
};

struct Stub final : StateBase {
    Trace &t;
    std::string name;
    bool drawable;
    Stub(Trace &trace, std::string n, bool d = true) : t(trace), name(std::move(n)), drawable(d) {}
    ~Stub() override {
        t(name + " ~delete");
        t.leave(this);
    }
    void ctor(const StateMachine *) override {
        t(name + " ctor");
        t.enter(this, name);
    }
    void dtor(const StateMachine *) override { t(name + " dtor"); }
    void pause(const StateMachine *) override { t(name + " pause"); }
    void resume(const StateMachine *) override { t(name + " resume"); }
    void update(StateMachine *) override { t(name + " update"); }
    void draw(const StateMachine *) override { t(name + " draw"); }
    void draw2d(const StateMachine *) override { t(name + " draw2d"); }
    void sleep(const StateMachine *) override { t(name + " sleep"); }
    void wakeup(const StateMachine *) override { t(name + " wakeup"); }
    bool isDrawable() override {
        t(name + " isDrawable");
        return drawable;
    }
    bool isKindOf(int kind) override {
        t(name + " isKindOf " + std::to_string(kind));
        return false;
    }
};

std::string number(double value) {
    std::ostringstream text;
    text << value;
    return text.str();
}

// ---------------------------------------------------------------- StateMachine ordering
void machine() {
    Trace t;
    auto sm = std::make_unique<StateMachine>();
    auto emit = [&](const std::string &section, const std::string &result = {}) {
        auto lines = t.take();
        lines.push_back(t.stack() + (result.empty() ? "" : " " + result));
        compare(section, lines);
    };
    sm->_switchState(new Stub(t, "A"));
    emit("switch A on empty");
    sm->_pushState(new Stub(t, "B"));
    emit("push B over A");
    sm->_pushState(new Stub(t, "C"));
    emit("push C over B");
    sm->_pushState(new Stub(t, "D"));
    emit("push D over C");
    sm->popState();
    emit("pop D");
    sm->popState();
    emit("pop C");
    sm->update(16.5);
    {
        auto lines = t.take();
        lines.push_back(t.stack());
        lines.push_back("= timestamp " + number(sm->getTimeStamp()));
        compare("update 16.5", lines);
    }
    sm->draw();
    emit("draw");
    emit("isDrawable", "result " + std::to_string(sm->isDrawable() ? 1 : 0));
    sm->_switchState(new Stub(t, "E"));
    emit("switch E over A,B");
    sm->popState();
    emit("pop E (last)");
    sm->popState();
    emit("pop empty");
    sm->update(-2.25);
    {
        auto lines = t.take();
        lines.push_back(t.stack());
        lines.push_back("= timestamp " + number(sm->getTimeStamp()));
        compare("update empty", lines);
    }
    emit("isDrawable empty", "result " + std::to_string(sm->isDrawable() ? 1 : 0));
    sm->_pushState(new Stub(t, "F", false));
    emit("push F on empty");
    emit("isDrawable F", "result " + std::to_string(sm->isDrawable() ? 1 : 0));
    sm->_pushState(new Stub(t, "G"));
    emit("push G over F");
    sm.reset();
    compare("~StateMachine F,G", t.take());
}

// ---------------------------------------------------------------- GSLoading / GS3DStuff hosts
struct Screen final : RetailLoadingScreen {
    Trace &t;
    std::unique_ptr<RetailLoadingBackground> value;
    bool created = false;
    explicit Screen(Trace &trace) : t(trace) {}
    RetailLoadingBackground *background() override { return value.get(); }
    RetailLoadingBackground &createBackground() override {
        t("ASprite::ASprite(\"./splash.bsprite\")");
        value = std::make_unique<RetailLoadingBackground>();
        created = true;
        return *value;
    }
    void beginDraw() override {
        t("device vt+0x18");
        t("driver vt+0x28");
    }
    void paintFrame(const RetailLoadingBackground &background, std::int32_t frame, std::int32_t x, std::int32_t y,
                    std::int32_t flags) override {
        require(&background == value.get(), "GSLoading::draw paints m_background");
        t(format("ASprite::PaintFrame(%lld, %lld, %lld, %lld)", frame, x, y, flags));
    }
    void endDraw() override {
        t("device vt+0x18");
        t("driver vt+0x2c");
    }
};

struct LoadingCallees final : RetailGSLoadingHost {
    Trace &t;
    Screen &s;
    bool loaded = false;
    int loadingUpdates = 0;
    RetailLoadingState *updated = nullptr;
    LoadingCallees(Trace &trace, Screen &screen) : t(trace), s(screen) {}
    void disableTouchScreen() override { t("TouchScreenBase::disable"); }
    void enableTouchScreen() override { t("TouchScreenBase::enable"); }
    void clearTouchScreen() override { t("TouchScreenBase::clear"); }
    void setText(std::int32_t slot, std::int32_t id) override {
        t(format("MenuManager::setText(%lld, int %lld, NULL)", slot, id));
    }
    void setText(std::int32_t slot, const char *text) override {
        t(format("MenuManager::setText(%lld, ", slot) + (text ? "text" : "NULL") + ", NULL)");
    }
    RetailLoadingScreen &screen() override { return s; }
    void setGameLoaded() override { loaded = true; }
    void loadingUpdate(RetailLoadingState &state) override {
        ++loadingUpdates;
        updated = &state;
    }
};

struct GameHost final : RetailGS3DStuffHost {
    Trace &t;
    RetailEventManager manager;
    std::uint32_t lastTimeWord = 0; // GS3DStuff::lastTime
    explicit GameHost(Trace &trace) : t(trace) {}
    RetailEventManager &events() override { return manager; }
    std::int32_t playerAmbientSound() override {
        t("PlayerTest::getAmbientSound = 37");
        return 37;
    }
    void playAmbientSound(std::int32_t id) override {
        // The host contract (retail_state_machine.h): SoundManager +0x8c = 1, playEx(id, NULL, true, 1.0f, 0,
        // true, 1.0f, NULL), +0x8c = 0 (the session's RetailWorldSound::playBracketed(id, true)).
        t(format("SoundManager::playEx(%lld, pos NULL, loop 1, 1.0, 0, 1, 1.0, cb NULL) +0x8c=1", id));
    }
    void showHud() override { t("CHudManager::show"); }
    void clearTouchScreen() override { t("TouchScreenBase::clear"); }
    std::uint32_t realTime() override {
        t("device getTimer");
        t("timer getRealTime");
        return 0x12345678u;
    }
    void setLastTime(std::uint32_t value) override { lastTimeWord = value; }
    void renderLock() override { t("Lock::render"); }
    // OG-250: GS3DStuff::update's callees are retail_gs3dstuff_update_test's (against its own oracle); this
    // host refuses at the first one.
#define OG250_NOT_HERE(signature)                                                                               \
    signature override { throw std::logic_error("GS3DStuff::update callee " #signature " (retail_gs3dstuff_update_test)"); }
    OG250_NOT_HERE(bool doorVehicleSet())
    OG250_NOT_HERE(void initializeDoorVehicleDriver())
    OG250_NOT_HERE(void clearDoorVehicle())
    OG250_NOT_HERE(void updateScenePools(std::int32_t))
    OG250_NOT_HERE(std::uint32_t lastTime())
    OG250_NOT_HERE(const RetailCameraNode &getCamera())
    OG250_NOT_HERE(void updateSpawnCenters())
    OG250_NOT_HERE(RetailGameObjectListEntity *firstObject(std::int32_t))
    OG250_NOT_HERE(RetailGameObjectListEntity *checkForDespawn(RetailGameObjectListEntity &))
    OG250_NOT_HERE(bool sceneNodeVisible(RetailGameObjectListEntity &))
    OG250_NOT_HERE(std::int32_t objectType(RetailGameObjectListEntity &))
    OG250_NOT_HERE(std::uint32_t objectFlags(RetailGameObjectListEntity &))
    OG250_NOT_HERE(void clearVehicles())
    OG250_NOT_HERE(void clearPickables())
    OG250_NOT_HERE(void appendVehicle(RetailGameObjectListEntity &))
    OG250_NOT_HERE(void appendPickable(RetailGameObjectListEntity &))
    OG250_NOT_HERE(void updatePlayer())
    OG250_NOT_HERE(void stepWorld(std::uint32_t))
    OG250_NOT_HERE(void stopPlayerBody())
    OG250_NOT_HERE(std::uint32_t playerMovementFlags())
    OG250_NOT_HERE(bool playerHasVehicle())
    OG250_NOT_HERE(void updatePlayerSceneNode())
    OG250_NOT_HERE(std::size_t vehicleCount())
    OG250_NOT_HERE(void stepVehicle(std::size_t))
    OG250_NOT_HERE(std::int32_t playerCarState())
    OG250_NOT_HERE(void checkVehicleProximity())
    OG250_NOT_HERE(void checkPickableProximity())
    OG250_NOT_HERE(void updateScripts(std::int32_t))
    OG250_NOT_HERE(void updateCamera(float))
    OG250_NOT_HERE(void updateWantedLevel(double))
    OG250_NOT_HERE(void updateTrails())
    OG250_NOT_HERE(void updateVisibility(std::uint32_t))
    OG250_NOT_HERE(void attachEvent(std::int32_t, RetailEventReceiver &))
#undef OG250_NOT_HERE
};

std::string hex(std::uint32_t value) { return format("0x%08llx", value); }

void transition(bool background) {
    Trace t;
    Screen screen(t);
    LoadingCallees callees(t, screen);
    GameHost game(t);
    RetailLoadingState state;
    RetailSprite *kept = nullptr;
    if (background) {
        screen.value = std::make_unique<RetailLoadingBackground>();
        kept = &screen.value->sprite;
    }
    StateMachine sm;
    sm._pushState(new Stub(t, "B"));
    t.take();

    // switchState<GSLoading> 0x2e7479: operator new(0xc), GSLoading(), _switchState.
    RetailGSLoading *gsl = nullptr;
    gsl = new RetailGSLoading(RetailGSLoadingOwners{state, callees}, [&] {
        t("~GSLoading (deleting)");
        t.leave(gsl);
    });
    sm._switchState(gsl);
    require(gsl->entered(), "GSLoading::ctor ran");
    t.enter(gsl, "GSLoading");
    {
        const std::string section =
            std::string("switchState GSLoading over B, m_background ") + (background ? "set" : "NULL");
        auto lines = t.take();
        lines.push_back(t.stack() + format(" +4 %lld +8 %lld", state.step(), state.percent()) + " m_background " +
                        (screen.value && &screen.value->sprite == kept ? "kept" : "new") + " +0x21 " +
                        (screen.value->unknown33 ? "1" : "0"));
        compare(section, lines);
    }
    require(screen.created == !background, "m_background is created only when NULL");
    if (!background)
        return; // ~StateMachine deletes GSLoading (its dtor callback first)

    // GSLoading::draw over the percent word (0 after ctor), and its progress frame over every original percent.
    sm.draw();
    compare("GSLoading::draw percent=0", t.take());
    for (const std::int32_t percent : {0, 1, 4, 5, 9, 10, 11, 50, 99, 100, 101, -1, -5, -6, -14, 2147483647,
                                       static_cast<std::int32_t>(-2147483647 - 1)}) {
        const auto rows = original("GSLoading::draw percent=" + std::to_string(percent));
        require(rows.size() == 7, "GSLoading::draw rows");
        const auto frame = format("ASprite::PaintFrame(%lld, 0, 0, 0)", RetailGSLoading::progressFrame(percent));
        require(rows[4] == frame, "GSLoading::draw progress frame of " + std::to_string(percent) + ": original " +
                                      rows[4] + ", native " + frame);
    }
    // GSLoading::update is the session's RetailLoadingState::update over the GSLoading words.
    sm.update(7.0);
    require(callees.loadingUpdates == 1 && callees.updated == &state, "GSLoading::update runs the loading step");
    require(t.take().empty(), "GSLoading::update has no other callee");

    // switchState<GS3DStuff> 0x2e2be9: operator new(0x1c), GS3DStuff() 0x2dc6d9, then _switchState.
    RetailGS3DStuff *g = nullptr;
    g = new RetailGS3DStuff(game, [&] { t.leave(g); });
    require(!g->unknownFlag20() && !g->isDrawableFlag() && g->unknown24() == 0 && !g->entered(),
            "GS3DStuff() writes +0x14 / +0x15 / +0x18 only");
    {
        const auto row = original("GS3DStuff() 0x2dc6d9");
        require(row.size() == 1, "GS3DStuff() row");
        const auto fields = row[0].substr(row[0].find("+0x14"));
        const auto native = format("+0x14 %lld +0x15 %lld +0x18 %lld", g->unknownFlag20() ? 1 : 0,
                                   g->isDrawableFlag() ? 1 : 0, g->unknown24());
        require(fields == native, "GS3DStuff() fields: original " + fields + ", native " + native);
    }
    sm._switchState(g);
    require(g->entered(), "GS3DStuff::ctor ran");
    t.enter(g, "GS3DStuff");
    {
        auto lines = t.take();
        lines.push_back(t.stack() + " returned GS3DStuff");
        lines.push_back(std::string("= s_bGameLoaded ") + (callees.loaded ? "1" : "0"));
        compare("switchState GS3DStuff over GSLoading", lines);
    }
    // isDrawable (+0x15, 0: no native code writes it, as no ported original does), isKindOf.
    {
        const auto rows = original("GS3DStuff::isDrawable");
        require(rows.size() == 2 && rows[0] == std::string("+0x15=0 = ") + (sm.isDrawable() ? "1" : "0"),
                "GS3DStuff::isDrawable is +0x15");
        std::vector<std::string> kinds;
        for (const int kind : {0, 1, 17, 18})
            kinds.push_back(std::to_string(kind) + " = " + (g->isKindOf(kind) ? "1" : "0"));
        compare("GS3DStuff::isKindOf", kinds);
    }
    for (const char *name : {"resume", "wakeup"}) {
        game.lastTimeWord = 0;
        if (std::string(name) == "resume")
            g->resume(&sm);
        else
            g->wakeup(&sm);
        auto lines = t.take();
        lines.push_back("= lastTime " + hex(game.lastTimeWord));
        compare(std::string("GS3DStuff::") + name, lines);
    }
    // The per-frame update (OG-250: retail_gs3dstuff_update_test) reaches its first callee; the draw is
    // the next stop.
    {
        const auto error = rejection([&] { sm.update(16.0); });
        require(error.find("GS3DStuff::update callee bool doorVehicleSet()") != std::string::npos,
                "GS3DStuff::update starts with GS3DStuff::s_vehicle: " + error);
        sm.draw();
        require(t.take() == std::vector<std::string>{"Lock::render"}, "GS3DStuff::draw is Lock::render");
    }
    // The pushState<GS*Menu> of the application without a bound RetailGSMenusHost (OG-285b: the states are
    // retail_gs_menus.h, tested by retail_gs_menus): each throws before T() and leaves the stack unchanged.
    {
        RetailApplicationStates states(sm);
        const std::pair<std::function<void()>, const char *> pushes[] = {
            {[&] { states.pushInGameMenu(); }, "pushState<GSInGameMenu> 0x2d40ad: GSInGameMenu::GSInGameMenu 0x2e2941"},
            {[&] { states.pushWeaponShopMenu(); },
             "pushState<GSWeaponShopMenu> 0x305cd9: GSWeaponShopMenu::GSWeaponShopMenu 0x2e3bfd"},
            {[&] { states.pushCarRepairMenu(); },
             "pushState<GSCarRepairMenu> 0x305cf9: GSCarRepairMenu::GSCarRepairMenu 0x2e16c5"},
            {[&] { states.pushCarRentalMenu(); },
             "pushState<GSCarRentalMenu> 0x305d35: GSCarRentalMenu::GSCarRentalMenu 0x2e12dd"},
            {[&] { states.pushFade(); }, "pushState<GSFade> 0x346cc1: GSFade::GSFade 0x2e1be1"},
        };
        for (const auto &push : pushes) {
            const auto error = rejection([&] { push.first(); });
            require(error.find(push.second) != std::string::npos, "Menu push refusal: " + error);
            require(t.take().empty() && t.stack() == "= stack [GS3DStuff]", "A refused push leaves the stack");
        }
    }
    // A push over GS3DStuff (GS3DStuff has no pause), the pop (resume), the pop of GS3DStuff.
    sm._pushState(new Stub(t, "M"));
    {
        auto lines = t.take();
        lines.push_back(t.stack());
        compare("push M over GS3DStuff", lines);
    }
    game.lastTimeWord = 0;
    sm.popState();
    {
        auto lines = t.take();
        lines.push_back(t.stack() + " lastTime " + hex(game.lastTimeWord));
        compare("pop M (GS3DStuff resumes)", lines);
    }
    // ~GS3DStuff: EventManager::detach(4, this +4) (the IEventReceiver base).
    require(game.manager.attachNow(4, g), "attach");
    sm.popState();
    require(game.manager.pendingDetachCount() == 1, "~GS3DStuff detaches");
    t("EventManager::detach(4, GS3DStuff+4)");
    {
        auto lines = t.take();
        lines.push_back(t.stack());
        compare("pop GS3DStuff", lines);
    }
    game.manager.refresh();
    // The only receiver of event 4 was the GS3DStuff's IEventReceiver: its detach empties the group.
    require(game.manager.groupCount() == 0, "the pending detach is EventManager::detach(4, IEventReceiver)");
}

void kinds() {
    Trace t;
    Screen screen(t);
    LoadingCallees callees(t, screen);
    RetailLoadingState state;
    RetailGSLoading gsl(RetailGSLoadingOwners{state, callees});
    std::vector<std::string> lines;
    for (const int kind : {0, 1, 17, 18})
        lines.push_back(std::to_string(kind) + " = " + (gsl.isKindOf(kind) ? "1" : "0"));
    compare("GSLoading::isKindOf", lines);
    require(rejection([&] { gsl.draw(nullptr); }).find("0x2e2d45") != std::string::npos,
            "GSLoading::draw before m_background refuses");
}

void assets(const std::string &directory) {
    ResourceFileSystem files(directory);
    const auto background = retailLoadLoadingBackground(files);
    require(background && background->unknown33, "ASprite(\"./splash.bsprite\") stores +0x21 = 1");
    const auto frames = background->sprite.frames.size();
    // GSLoading::draw paints frames 0, 1 and progressFrame(percent). The retail load shows "100%" last and ends
    // at percent 101 (retail_world_session_assets checks the session's own m_background against it): frame 22.
    const auto last = RetailGSLoading::progressFrame(101);
    require(last == 22 && static_cast<std::int32_t>(frames) > last,
            "./splash.bsprite has every progress frame (" + std::to_string(frames) + " frames)");
    std::cout << "splash.bsprite: " << frames << " frames; GSLoading::draw paints 0, 1 and 2.." << last << '\n';
    ResourceFileSystem empty(std::filesystem::temp_directory_path() / "og249-missing-resources");
    require(!rejection([&] { retailLoadLoadingBackground(empty); }).empty(), "A missing ./splash.bsprite refuses");
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string directory;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                directory = argv[++i];
            else
                throw std::invalid_argument("usage: retail_state_machine_test [--assets <dir>]");
        }
        machine();
        transition(true);
        transition(false);
        kinds();
        if (!directory.empty())
            assets(directory);
        std::cout << "retail_state_machine_test passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_state_machine_test failed: " << error.what() << '\n';
        return 1;
    }
}
