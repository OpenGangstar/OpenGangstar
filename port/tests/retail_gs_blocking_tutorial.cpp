// OG-351: the GSBlockingTutorial application state (retail_gs_blocking_tutorial.h) over the native StateMachine
// (OG-249), compared with the original execution of port/build/reviews/OG-351/og351_oracle.py
// (retail_gs_blocking_tutorial_original.inc): pushState<GSBlockingTutorial> over a state below (the ctor's
// TouchScreenBase::clear, ScriptManager::pause, CHudManager::lock, MenuManager popAll / getDepth / hideTexts /
// push("BlockingTutorial")), GSBlockingTutorial::update (a menu above it, the signed dismissal compare, the
// popState through dtor: showTexts, CHudManager::unlock, ScriptManager::resume), the constructor's field and
// every other vtable slot (isKindOf, isDrawable, draw, draw2d, pause, resume, sleep, wakeup), and the pushes
// refused before / after the state's ctor.
#include "retail_gs_blocking_tutorial.h"

#include <cstdio>
#include <iostream>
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
#include "retail_gs_blocking_tutorial_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

std::string format(const char *pattern, long long a = 0, long long b = 0) {
    char text[256];
    std::snprintf(text, sizeof text, pattern, a, b);
    return text;
}

std::set<std::string> compared;

// The original rows of a section, without the allocator lines (operator new / delete: native allocation sizes
// differ; the state's lifetime is checked through its destructor).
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

struct Host final : RetailGSBlockingTutorialHost {
    Trace &t;
    std::int32_t depthValue = 0;
    StateMachine *machine = nullptr;
    explicit Host(Trace &trace) : t(trace) {}
    void clearTouchScreen() override { t("TouchScreenBase::clear"); }
    void pauseScripts() override { t("ScriptManager::pause"); }
    void resumeScripts() override { t("ScriptManager::resume"); }
    void lockHud() override { t("CHudManager::lock"); }
    void unlockHud() override { t("CHudManager::unlock"); }
    void popAllMenus(bool silent) override { t(format("MenuManager::popAll(%lld)", silent)); }
    std::int32_t menuDepth() override {
        t(format("MenuManager::getDepth = %lld", depthValue));
        return depthValue;
    }
    void hideMenuTexts() override { t("MenuManager::hideTexts"); }
    void showMenuTexts() override { t("MenuManager::showTexts"); }
    void pushMenu(const char *name, bool silent) override {
        t(std::string("MenuManager::push(") + name + ", " + (silent ? "1" : "0") + ")");
    }
    void popApplicationState() override {
        require(machine != nullptr, "popState without the application StateMachine");
        machine->popState();
    }
};

void cases() {
    struct Case {
        const char *title;
        std::int32_t depth, depthAfter;
    };
    const Case all[] = {{"depth 1, a menu above", 0, 1},
                        {"depth 0, dismissed", 0, 0},
                        {"depth 3, a menu above", 2, 3},
                        {"depth 2, dismissed", 2, 2},
                        {"depth 1 under 2, dismissed", 2, 1},
                        {"depth -1 under 0, dismissed", 0, -1},
                        {"depth 0 over -5, a menu above", -5, 0}};
    for (const auto &c : all) {
        Trace t;
        Host host(t);
        host.depthValue = c.depth;
        StateMachine sm;
        sm._pushState(new Below(t));
        t.take();
        host.machine = &sm;
        bool alive = true;
        auto &state = retailPushGSBlockingTutorial(sm, host, [&t, &alive] {
            t("~GSBlockingTutorial (deleting)");
            t.leave("GSBlockingTutorial");
            alive = false;
        });
        require(state.entered(), "GSBlockingTutorial::ctor ran");
        t.live.push_back("GSBlockingTutorial");
        auto lines = t.take();
        lines.push_back(t.stack() + format(" +4 %lld", state.depth()));
        compare(std::string("pushState<GSBlockingTutorial> over B, ") + c.title, lines);
        host.depthValue = c.depthAfter;
        sm.update(16.0);
        lines = t.take();
        lines.push_back(t.stack());
        compare(std::string("GSBlockingTutorial::update, ") + c.title, lines);
        require(alive == (c.depthAfter > c.depth), "GSBlockingTutorial stays only while a menu is above it");
    }
}

void statics() {
    Trace t;
    Host host(t);
    StateMachine sm;
    RetailGSBlockingTutorial state(host);
    compare("GSBlockingTutorial()", {format("= +4 %lld", state.depth())});
    std::vector<std::string> kinds;
    for (const int kind : {0, 1, 2, 3, 7})
        kinds.push_back(format("%lld = %lld", kind, state.isKindOf(kind)));
    compare("GSBlockingTutorial::isKindOf", kinds);
    compare("GSBlockingTutorial::isDrawable", {format("= %lld", state.isDrawable())});
    for (const char *slot : {"draw", "draw2d", "pause", "resume", "sleep", "wakeup"}) {
        const std::string name = slot;
        if (name == "draw")
            state.draw(&sm);
        else if (name == "draw2d")
            state.draw2d(&sm);
        else if (name == "pause")
            state.pause(&sm);
        else if (name == "resume")
            state.resume(&sm);
        else if (name == "sleep")
            state.sleep(&sm);
        else
            state.wakeup(&sm);
        compare("GSBlockingTutorial::" + name, {format("= %lld calls", static_cast<long long>(t.take().size()))});
    }
}

struct ThrowingPause final : StateBase {
    void pause(const StateMachine *) override { throw std::runtime_error("pause refused"); }
};

void refusals() {
    {
        // The pause of the state below throws: the state is not pushed, so the push deletes it.
        Trace t;
        Host host(t);
        StateMachine sm;
        sm._pushState(new ThrowingPause);
        bool released = false, threw = false;
        try {
            retailPushGSBlockingTutorial(sm, host, [&] { released = true; });
        } catch (const std::runtime_error &) {
            threw = true;
        }
        require(threw && released && t.lines.empty(), "a refused pushState<GSBlockingTutorial> deletes the state");
    }
    {
        // A ctor callee throws (an unbound host names its original call): the state stays pushed, owned by the
        // machine, which deletes it.
        struct Refusing final : RetailGSBlockingTutorialHost {
            void clearTouchScreen() override {}
            void pauseScripts() override { throw std::logic_error("unbound host: ScriptManager::pause 0x33d105"); }
            void resumeScripts() override {}
            void lockHud() override {}
            void unlockHud() override {}
            void popAllMenus(bool) override {}
            std::int32_t menuDepth() override { return 0; }
            void hideMenuTexts() override {}
            void showMenuTexts() override {}
            void pushMenu(const char *, bool) override {}
            void popApplicationState() override {}
        } host;
        bool released = false;
        bool created = false;
        {
            StateMachine sm;
            bool threw = false;
            try {
                retailPushGSBlockingTutorial(sm, host, [&] { released = true; },
                                             [&](RetailGSBlockingTutorial &) { created = true; });
            } catch (const std::logic_error &) {
                threw = true;
            }
            require(threw && created && !released, "a ctor exception leaves GSBlockingTutorial pushed");
        }
        require(released, "~StateMachine deletes the pushed GSBlockingTutorial");
    }
}

void allCompared() {
    for (const auto &row : originalRows)
        require(compared.count(row.section) == 1, std::string("Original section not compared: ") + row.section);
}
} // namespace

int main() {
    try {
        cases();
        statics();
        refusals();
        allCompared();
        std::cout << "retail_gs_blocking_tutorial_test passed (" << compared.size() << " sections)\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_gs_blocking_tutorial_test failed: " << error.what() << '\n';
        return 1;
    }
}
