// OG-285b: the GSInGameMenu, GSCarRentalMenu, GSWeaponShopMenu, GSCarRepairMenu and GSFade application states
// (retail_gs_menus.h) over the native StateMachine (OG-249), and the MenuManager / Menus callees they reach
// (menu_runtime_fx.h: MenuManager::getState / isCurrentState / topSetVisible / showTexts / hideTexts,
// Menus::Dialog::SetMessage, Menus::ConfirmPayment::SetPrice, Menus::Confirm::Confirmed), compared with the
// original execution of port/build/reviews/OG-285/og285b_oracle.py (retail_gs_menus_original.inc): every
// constructor's fields and vtable slot, the pushes over a state below, every update branch to the popState,
// the draw2d fades (alpha, 32-bit wrap, the <= 0 skip), and the RetailApplicationStates routing (K27 / K42
// shop pushes, K44 in-game menu, K40 fade) with its unbound throw.
#include "menu_runtime_fx.h"
#include "retail_gs_busted_menu.h"
#include "retail_gs_menus.h"
#include "retail_state_machine.h"

#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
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
#include "retail_gs_menus_original.inc"
};

int checks = 0;
void require(bool value, const std::string &message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}

std::string format(const char *pattern, long long a = 0, long long b = 0, long long c = 0, long long d = 0,
                   long long e = 0) {
    char text[256];
    std::snprintf(text, sizeof text, pattern, a, b, c, d, e);
    return text;
}

std::set<std::string> compared;

std::vector<std::string> original(const std::string &section) {
    std::vector<std::string> out;
    bool found = false;
    for (const auto &row : originalRows) {
        if (section != row.section)
            continue;
        found = true;
        out.push_back(row.line);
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

// ---------------------------------------------------------------- the trace and the fake host
struct Trace {
    std::vector<std::string> lines;
    std::vector<std::string> live; // the states on the machine, bottom first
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
        std::string text = "[";
        for (std::size_t i = 0; i < live.size(); ++i)
            text += (i ? "," : "") + live[i];
        return text + "]";
    }
    std::vector<std::string> take() { return std::exchange(lines, {}); }
};

struct Below final : StateBase {
    Trace &t;
    explicit Below(Trace &trace) : t(trace) {}
    ~Below() override { t.leave("B"); }
    void ctor(const StateMachine *) override { t.live.push_back("B"); }
    void dtor(const StateMachine *) override { t("B dtor"); }
    void pause(const StateMachine *) override { t("B pause"); }
    void resume(const StateMachine *) override { t("B resume"); }
};

struct Config {
    std::int32_t depth = 0, cost = 0, ambient = 0;
    bool confirmed = false, current = false, vehicle = false, skip = false;
};

// Opaque addresses the states pass back to the host (never dereferenced by the states).
char vehicleStorage, dialogStorage;
RetailVehicle *const vehicleRef = reinterpret_cast<RetailVehicle *>(&vehicleStorage);
RetailMenuState *const dialogRef = reinterpret_cast<RetailMenuState *>(&dialogStorage);

struct Host final : RetailGSMenusHost {
    Trace &t;
    Config c;
    StateMachine &machine;
    RetailGSMenuStatics words;
    Host(Trace &trace, Config config, StateMachine &sm) : t(trace), c(config), machine(sm) {
        words.additionMenuDepth = 0x5a5a; // the oracle's initial iAdditionMenuDepth
        words.skipFadeIn = c.skip;
    }
    std::string vehicleName(RetailVehicle &v) const {
        require(&v == vehicleRef, "the state passes back the PlayerTest::getVehicle result");
        return "vehicle";
    }
    RetailGSMenuStatics &statics() override { return words; }
    void clearTouchScreen() override { t("TouchScreenBase::clear"); }
    void setDrawAll(bool v) override { t(format("Application::SetDrawAll(%lld)", v)); }
    void pauseScripts() override { t("ScriptManager::pause"); }
    void resumeScripts() override { t("ScriptManager::resume"); }
    void hideHud() override { t("CHudManager::hide"); }
    void showHud() override { t("CHudManager::show"); }
    void lockHud() override { t("CHudManager::lock"); }
    void unlockHud() override { t("CHudManager::unlock"); }
    std::int32_t menuDepth() override {
        t(format("MenuManager::getDepth = %lld", c.depth));
        return c.depth;
    }
    std::int32_t pagesUnderMap() override { return c.depth; } // OG-750: no call of the original's
    void hideMenuTexts() override { t("MenuManager::hideTexts"); }
    void showMenuTexts() override { t("MenuManager::showTexts"); }
    void pushMenu(const char *name, bool silent) override {
        t(std::string("MenuManager::push(") + name + format(", %lld)", silent));
    }
    void topMenuSetVisible(bool v) override { t(format("MenuManager::topSetVisible(%lld)", v)); }
    bool isCurrentMenuState(const char *name) override {
        t(std::string("MenuManager::isCurrentState(") + name + format(") = %lld", c.current));
        return c.current;
    }
    RetailMenuState *menuState(const char *name) override {
        t(std::string("MenuManager::getState(") + name + ")");
        return dialogRef;
    }
    std::int32_t repairCost() override {
        t(format("MenuManager::getRepairCost = %lld", c.cost));
        return c.cost;
    }
    void setDialogMessage(RetailMenuState *dialog, std::int32_t message) override {
        require(dialog == dialogRef, "SetMessage runs on the getState result");
        t(format("Menus::Dialog::SetMessage(0x%llx)", message));
    }
    void setConfirmPaymentPrice(RetailMenuState *dialog, std::int32_t price) override {
        require(dialog == dialogRef, "SetPrice runs on the getState result");
        t(format("Menus::ConfirmPayment::SetPrice(%lld)", price));
    }
    bool confirmed(RetailMenuState *confirm) override {
        require(confirm == dialogRef, "Confirmed runs on the getState result");
        t(format("Menus::Confirm::Confirmed = %lld", c.confirmed));
        return c.confirmed;
    }
    void pauseAllSounds() override { t("SoundManager::pauseAllSounds"); }
    void resumeAllSounds() override { t("SoundManager::resumeAllSounds"); }
    void playSound(std::int32_t id, bool loop) override { t(format("SoundManager::playEx(%lld, loop %lld)", id, loop)); }
    void setCameraTouchScreenInputs(bool v) override { t(format("CameraManager::setTouchScreenInputs(%lld)", v)); }
    void stopPlayer() override { t("PlayerTest::Stop"); }
    RetailVehicle *playerVehicle() override {
        t(std::string("PlayerTest::getVehicle = ") + (c.vehicle ? "vehicle" : "NULL"));
        return c.vehicle ? vehicleRef : nullptr;
    }
    std::int32_t playerAmbientSound() override {
        t(format("PlayerTest::getAmbientSound = %lld", c.ambient));
        return c.ambient;
    }
    void subPlayerCash(std::int32_t amount) override { t(format("PlayerTest::subCash(%lld)", amount)); }
    void stopVehicle(RetailVehicle &v) override {
        vehicleName(v);
        t("Vehicle::Stop");
    }
    void repairVehicle(RetailVehicle &v) override { t("Vehicle::repair(" + vehicleName(v) + ")"); }
    void updateCarSounds(RetailVehicle &v) override { t("Vehicle::UpdateCarSounds(" + vehicleName(v) + ")"); }
    void immobilizeVehicle(RetailVehicle &v) override { t("Vehicle::immobilize(" + vehicleName(v) + ")"); }
    void mobilizeVehicle(RetailVehicle &v) override { t("Vehicle::mobilize(" + vehicleName(v) + ")"); }
    void recordRepair(std::int32_t amount) override { t(format("AchievementManager::recordRepair(%lld)", amount)); }
    std::array<std::int32_t, 2> screenDimensions() override {
        t("Application::GetScreenDimensions = 480x320");
        return {480, 320};
    }
    void bindVideoDriver() override { t("device getVideoDriver"); }
    void drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) override {
        t(format("IVideoDriver::draw2DRectangle(0x%08llx, rect(0, 0, %lld, %lld), NULL)", color, width, height));
    }
    void popApplicationState() override { machine.popState(); }
};

const char *stateName(RetailGSShopMenu::Kind kind) {
    return kind == RetailGSShopMenu::Kind::carRental ? "GSCarRentalMenu" : "GSWeaponShopMenu";
}

// One pushed state over a Below, as the oracle's World.
struct Rig {
    Trace t;
    StateMachine sm;
    Host host;
    StateBase *state = nullptr;
    std::string name;
    std::function<std::string()> fields;
    explicit Rig(Config c) : host(t, c, sm) {}
    std::function<void()> released(const std::string &n) {
        return [this, n] {
            t("~" + n + " (deleting)");
            t.leave(n);
            state = nullptr;
        };
    }
    void pushBelow() {
        sm._pushState(new Below(t));
        t.take();
    }
    template <class T> T &pushed(T &s, const std::string &n) {
        state = &s;
        name = n;
        t.live.push_back(n);
        return s;
    }
    std::vector<std::string> emit() {
        auto lines = t.take();
        std::string extra = state && fields ? fields() + " " : "";
        lines.push_back("= stack " + t.stack() + " " + extra +
                        format("statics %lld,%lld +0x8c 0", host.words.additionMenuDepth, host.words.skipFadeIn));
        return lines;
    }
    void update(double ms, const std::string &section) {
        sm.update(ms);
        compare(section, emit());
    }
    void draw2d(const std::string &section) {
        state->draw2d(&sm);
        auto lines = t.take();
        lines.push_back("= drawn");
        compare(section, lines);
    }
};

std::string ingameFields(const RetailGSInGameMenu &s) {
    return format("+4 %lld +8 %lld +c %lld +10 %lld", s.phase(), s.timer(), s.duration(), s.depth());
}
std::string repairFields(const RetailGSCarRepairMenu &s) {
    return format("+4 %lld +8 %lld +c %lld +10 %lld", s.phase(), s.duration(), s.timer(), s.depth()) + " +14 " +
           (s.vehicle() ? "vehicle" : "NULL");
}
std::string fadeFields(const RetailGSFade &s) {
    return format("+4 %lld +8 %lld +c %lld", s.phase(), s.duration(), s.timer()) + " +10 " +
           (s.vehicle() ? "vehicle" : "NULL");
}

RetailGSInGameMenu &pushInGame(Rig &r, const std::string &section) {
    r.pushBelow();
    auto &s = r.pushed(retailPushGSInGameMenu(r.sm, r.host, r.released("GSInGameMenu")), "GSInGameMenu");
    r.fields = [&s] { return ingameFields(s); };
    compare(section, r.emit());
    return s;
}
RetailGSCarRepairMenu &pushRepair(Rig &r, const std::string &section) {
    r.pushBelow();
    auto &s = r.pushed(retailPushGSCarRepairMenu(r.sm, r.host, r.released("GSCarRepairMenu")), "GSCarRepairMenu");
    r.fields = [&s] { return repairFields(s); };
    compare(section, r.emit());
    return s;
}
RetailGSFade &pushFade(Rig &r, const std::string &section) {
    r.pushBelow();
    auto &s = r.pushed(retailPushGSFade(r.sm, r.host, r.released("GSFade")), "GSFade");
    r.fields = [&s] { return fadeFields(s); };
    compare(section, r.emit());
    return s;
}

// ---------------------------------------------------------------- constructors and vtable slots
void statics() {
    Trace t;
    StateMachine sm;
    Host host(t, {}, sm);
    std::vector<std::pair<std::string, std::unique_ptr<StateBase>>> states;
    states.emplace_back("GSInGameMenu", std::make_unique<RetailGSInGameMenu>(host));
    states.emplace_back("GSCarRentalMenu", std::make_unique<RetailGSShopMenu>(RetailGSShopMenu::Kind::carRental, host));
    states.emplace_back("GSWeaponShopMenu", std::make_unique<RetailGSShopMenu>(RetailGSShopMenu::Kind::weaponShop, host));
    states.emplace_back("GSCarRepairMenu", std::make_unique<RetailGSCarRepairMenu>(host));
    states.emplace_back("GSFade", std::make_unique<RetailGSFade>(host));
    for (auto &[nm, s] : states) {
        // T(): the fields (sizes 0x14 / 4 / 4 / 0x18 / 0x14); GSFade's +4 / +0x10 are unwritten in the
        // original and native 0.
        std::string fields;
        if (auto *g = dynamic_cast<RetailGSInGameMenu *>(s.get()))
            fields = "= size 20 " + ingameFields(*g);
        else if (auto *r = dynamic_cast<RetailGSCarRepairMenu *>(s.get()))
            fields = "= size 24 " + repairFields(*r);
        else if (auto *f = dynamic_cast<RetailGSFade *>(s.get())) {
            fields = "= size 20 +4 unwritten" + format(" +8 %lld +c %lld", f->duration(), f->timer()) + " +10 unwritten";
            require(f->phase() == 0 && !f->vehicle(), "GSFade's unwritten +4 / +0x10 are native 0");
        } else
            fields = "= size 4";
        if (fields.find("+14 NULL") != std::string::npos)
            fields.replace(fields.find("+14 NULL"), 8, "+14 0");
        compare(nm + "()", {fields});
        std::vector<std::string> kinds;
        for (int kind : {0, 3, 4, 5, 6, 16, 23})
            kinds.push_back(format("%lld = %lld", kind, s->isKindOf(kind)));
        compare(nm + "::isKindOf", kinds);
        compare(nm + "::isDrawable", {format("= %lld", s->isDrawable())});
        std::vector<std::pair<std::string, std::function<void()>>> slots{
            {"draw", [&] { s->draw(&sm); }},     {"pause", [&] { s->pause(&sm); }}, {"resume", [&] { s->resume(&sm); }},
            {"sleep", [&] { s->sleep(&sm); }}, {"wakeup", [&] { s->wakeup(&sm); }}};
        if (nm == "GSCarRentalMenu" || nm == "GSWeaponShopMenu") {
            slots.emplace_back("draw2d", [&] { s->draw2d(&sm); });
            slots.emplace_back("update", [&] { s->update(&sm); });
        }
        for (auto &[what, call] : slots) {
            call();
            compare(nm + "::" + what, {format("= %lld calls", static_cast<long long>(t.take().size()))});
        }
    }
}

// ---------------------------------------------------------------- GSInGameMenu
// OG-750 (deviation): a caption that the ctor counted and that is closed before the Map comes. The original's
// (port/build/reviews/OG-724/review/arm/og750_oracle.py) leaves the pause at the first update after the Map's push.
void captionClosedInTheFade() {
    for (const int pages : {1, 2}) {
        for (const int closed : {0, 1, 2}) {
            if (closed > pages) continue;
            Trace trace;
            StateMachine sm;
            Host host(trace, Config{}, sm);
            host.c.depth = pages;
            bool gone = false;
            auto &s = retailPushGSInGameMenu(sm, host, [&] { gone = true; });
            require(host.words.additionMenuDepth == pages, "0x2e28ec counts the pages under the pause");
            sm.update(100.0);
            host.c.depth = pages - closed;
            sm.update(60.0); // pushes the Map
            require(s.phase() == 1 && host.words.additionMenuDepth == pages - closed, "the Map's depth starts at the pages left");
            host.c.depth = pages - closed + 1;
            for (int i = 0; i < 5; ++i) sm.update(16.0);
            require(s.phase() == 1, "the pause ended under its open Map");
            host.c.depth = pages - closed;
            sm.update(16.0);
            require(s.phase() == 2, "the pause did not end with its Map");
            sm.update(400.0);
            require(gone, "the pause did not pop itself");
        }
    }
    // A caption that opens in that time keeps the pause until it is closed too, as in the original.
    Trace trace;
    StateMachine sm;
    Host host(trace, Config{}, sm);
    host.c.depth = 0;
    auto &s = retailPushGSInGameMenu(sm, host);
    host.c.depth = 1;
    sm.update(150.0);
    require(host.words.additionMenuDepth == 0, "a caption that came later is not counted");
    host.c.depth = 1; // the Map is closed, the caption is open
    sm.update(16.0);
    require(s.phase() == 1, "the caption is under the pause");
    host.c.depth = 0;
    sm.update(16.0);
    require(s.phase() == 2, "the pause ends with the caption");
}

void inGameMenu() {
    struct Step {
        double ms;
        std::function<void(Config &)> change;
    };
    const auto none = [](Config &) {};
    const auto depth = [](std::int32_t d) { return [d](Config &c) { c.depth = d; }; };
    struct Case {
        std::string title;
        Config config;
        std::vector<Step> steps;
    };
    std::vector<Case> cases{
        {"fade in, map, fade out", Config{2, 0, 77, false, false, false, false},
         {{100.0, none}, {49.75, none}, {50.0, none}, {16.0, depth(3)}, {16.0, depth(2)}, {200.0, none}, {150.5, none}}},
        {"skip fade in, blocking tutorial current", Config{0, 0, -3, false, true, false, true},
         {{150.0, none}, {5.0, depth(1)}, {5.0, depth(0)}, {0.0, none}}},
        {"depth below the ctor depth", Config{5, 0, 9, false, false, false, false},
         {{1000.0, none}, {1.0, depth(4)}, {349.0, none}, {1.0, none}}},
    };
    for (auto &k : cases) {
        Rig r(k.config);
        pushInGame(r, "push GSInGameMenu, " + k.title);
        for (std::size_t i = 0; i < k.steps.size(); ++i) {
            k.steps[i].change(r.host.c);
            r.update(k.steps[i].ms, format("GSInGameMenu::update %lld, ", static_cast<long long>(i)) + k.title);
        }
        require(r.state == nullptr && r.t.live.size() == 1, "GSInGameMenu pops itself (" + k.title + ")");
    }
    Rig r(Config{1});
    auto &s = pushInGame(r, "push GSInGameMenu, draw2d");
    for (int timer : {150, 149, 1, 0, -1, 75, 300, 8421505}) {
        s.setTimer(timer);
        r.draw2d(format("GSInGameMenu::draw2d phase 0 timer %lld", timer));
    }
    s.setTimer(0);
    r.update(0.0, "GSInGameMenu::update to phase 1, draw2d");
    s.setTimer(5);
    r.draw2d("GSInGameMenu::draw2d phase 1 timer 5");
    r.update(0.0, "GSInGameMenu::update to phase 2, draw2d");
    for (int timer : {350, 349, 2, 1, 0, -5, 700}) {
        s.setTimer(timer);
        r.draw2d(format("GSInGameMenu::draw2d phase 2 timer %lld", timer));
    }
}

// ---------------------------------------------------------------- GSCarRentalMenu / GSWeaponShopMenu
void shops() {
    for (const auto kind : {RetailGSShopMenu::Kind::carRental, RetailGSShopMenu::Kind::weaponShop}) {
        const std::string nm = stateName(kind);
        Rig r(Config{1});
        r.pushBelow();
        auto &s = r.pushed(retailPushGSShopMenu(r.sm, kind, r.host, r.released(nm)), nm);
        require(s.kind() == kind, "the shop kind");
        compare("push " + nm, r.emit());
        r.update(16.0, "update " + nm);
        r.sm.popState();
        compare("popState " + nm, r.emit());
    }
}

// ---------------------------------------------------------------- GSCarRepairMenu
void carRepair() {
    struct Case {
        std::string title;
        Config config;
        std::vector<std::pair<double, int>> steps; // ms, new depth (-1: unchanged)
    };
    std::vector<Case> cases{
        {"paid with a vehicle", Config{1, 750, 0, true, false, true},
         {{5.0, 2}, {5.0, 1}, {200.0, -1}, {50.0, -1}, {0.5, -1}, {999.0, -1}, {2.0, -1}, {250.0, -1}, {0.25, -1},
          {1000.0, -1}, {250.0, -1}, {1.0, -1}}},
        {"refused with a vehicle", Config{0, 750, 0, false, false, true}, {{16.0, -1}}},
        {"confirmed without a vehicle", Config{3, -20, 0, true, false, false}, {{16.0, 2}}},
    };
    for (auto &k : cases) {
        Rig r(k.config);
        pushRepair(r, "push GSCarRepairMenu, " + k.title);
        for (std::size_t i = 0; i < k.steps.size(); ++i) {
            if (k.steps[i].second >= 0)
                r.host.c.depth = k.steps[i].second;
            r.update(k.steps[i].first, format("GSCarRepairMenu::update %lld, ", static_cast<long long>(i)) + k.title);
        }
        require(r.state == nullptr, "GSCarRepairMenu pops itself (" + k.title + ")");
    }
    Rig r(Config{0, 1, 0, true, false, true});
    auto &s = pushRepair(r, "push GSCarRepairMenu, draw2d");
    s.setTimer(10);
    r.draw2d("GSCarRepairMenu::draw2d phase 0");
    r.update(0.0, "GSCarRepairMenu::update to phase 1, draw2d");
    for (int timer : {250, 249, 1, 0, -1, 125}) {
        s.setTimer(timer);
        r.draw2d(format("GSCarRepairMenu::draw2d phase 1 timer %lld", timer));
    }
    s.setTimer(0);
    r.update(1.0, "GSCarRepairMenu::update to phase 2, draw2d");
    for (int timer : {1000, -7}) {
        s.setTimer(timer);
        r.draw2d(format("GSCarRepairMenu::draw2d phase 2 timer %lld", timer));
    }
    s.setTimer(0);
    r.update(1.0, "GSCarRepairMenu::update to phase 3, draw2d");
    for (int timer : {250, 249, 1, 0, -1}) {
        s.setTimer(timer);
        r.draw2d(format("GSCarRepairMenu::draw2d phase 3 timer %lld", timer));
    }
}

// ---------------------------------------------------------------- GSFade
void fade() {
    struct Case {
        std::string title;
        bool vehicle;
        std::vector<double> steps;
    };
    for (const auto &k : std::vector<Case>{{"with a vehicle", true, {100.0, 150.0, 0.5, 249.0, 2.0, 248.0, 1.0}},
                                           {"without a vehicle", false, {251.0, 300.0}}}) {
        Config c;
        c.vehicle = k.vehicle;
        Rig r(c);
        pushFade(r, "push GSFade, " + k.title);
        for (std::size_t i = 0; i < k.steps.size(); ++i)
            r.update(k.steps[i], format("GSFade::update %lld, ", static_cast<long long>(i)) + k.title);
        require(r.state == nullptr, "GSFade pops itself (" + k.title + ")");
    }
    Rig r(Config{});
    auto &s = pushFade(r, "push GSFade, draw2d");
    for (int timer : {250, 249, 1, 0, -1}) {
        s.setTimer(timer);
        r.draw2d(format("GSFade::draw2d phase 0 timer %lld", timer));
    }
    s.setTimer(0);
    r.update(1.0, "GSFade::update to phase 1, draw2d");
    for (int timer : {250, 125, 1, 0, -3}) {
        s.setTimer(timer);
        r.draw2d(format("GSFade::draw2d phase 1 timer %lld", timer));
    }
    // A zero duration is __aeabi_idiv0 (unreachable after ctor): an explicit throw.
    bool threw = false;
    try {
        retailGSMenuFadeRatio(1, 0, "test");
    } catch (const std::logic_error &) {
        threw = true;
    }
    require(threw, "a zero fade duration throws");
}

// ---------------------------------------------------------------- RetailApplicationStates routing
void applicationStates() {
    Trace t;
    StateMachine sm;
    RetailApplicationStates states(sm);
    // Unbound: every push throws naming the push and the constructor; nothing is pushed.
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
    for (const auto &[push, text] : pushes) {
        std::string what;
        try {
            push();
        } catch (const std::logic_error &error) {
            what = error.what();
        }
        require(what.find(text) != std::string::npos && what.find("RetailGSMenusHost") != std::string::npos,
                std::string("unbound push throws: ") + what);
    }
    sm._pushState(new Below(t));
    t.take();
    Host host(t, Config{4, 0, 0, false, false, true}, sm);
    states.bindMenus(host);
    // K42 / K27: the shop pushes run the real states.
    auto &rental = states.pushCarRentalMenu();
    require(rental.kind() == RetailGSShopMenu::Kind::carRental && rental.entered(), "pushCarRentalMenu pushes GSCarRentalMenu");
    auto lines = t.take();
    require(lines.size() == 8 && lines[0] == "B pause" && lines[6] == "MenuManager::push(InGameCarRental, 0)",
            "GSCarRentalMenu::ctor runs over the bound host: " + join(lines));
    sm.popState();
    t.take();
    auto &shop = states.pushWeaponShopMenu();
    require(shop.kind() == RetailGSShopMenu::Kind::weaponShop && shop.isKindOf(23), "pushWeaponShopMenu");
    sm.popState();
    t.take();
    auto &repair = states.pushCarRepairMenu();
    require(repair.depth() == 4 && repair.vehicle() == vehicleRef, "pushCarRepairMenu runs GSCarRepairMenu::ctor");
    sm.popState();
    t.take();
    // K44: the in-game menu writes the application statics.
    auto &menu = states.pushInGameMenu();
    require(menu.depth() == 4 && host.statics().additionMenuDepth == 4, "pushInGameMenu: iAdditionMenuDepth");
    sm.popState();
    t.take();
    // K40: SideMissionManager::fadeInFadeOut's GSFade.
    auto &fadeState = states.pushFade();
    require(fadeState.vehicle() == vehicleRef && fadeState.duration() == 250, "pushFade runs GSFade::ctor");
    sm.popState();
    t.take();
    retailGSInGameMenuSkipFadeIn(host.statics());
    require(host.statics().skipFadeIn, "GSInGameMenu::skipFadeIn 0x2e2665");
}

// ---------------------------------------------------------------- the MenuManager / Menus callees
struct World {
    std::deque<char> storage = std::deque<char>(256);
    std::map<std::string, int> named;
    std::vector<std::string> log;
    RetailFxRef ref(int i) { return reinterpret_cast<RetailFxRef>(&storage[static_cast<std::size_t>(i)]); }
    int index(RetailFxRef r) const {
        for (std::size_t i = 0; i < storage.size(); ++i)
            if (reinterpret_cast<const char *>(r) == &storage[i])
                return static_cast<int>(i);
        throw std::runtime_error("unknown character");
    }
};

[[noreturn]] void unexpected(const char *what) { throw std::logic_error(std::string("unexpected host call ") + what); }

struct FakeRenderFX final : RetailRenderFXHost {
    World &w;
    explicit FakeRenderFX(World &world) : w(world) {}
    // OG-692: the references RetailFxHeld counts; a character let go more often than held throws.
    std::map<RetailFxRef, int> references;
    void addRef(RetailFxRef c) override { ++references[c]; }
    void dropRef(RetailFxRef c) override {
        const auto found = references.find(c);
        if (found == references.end()) throw std::logic_error("dropRef without addRef");
        if (!--found->second) references.erase(found);
    }
    int32_t orientation() override { unexpected("orientation"); }
    RetailFxGeometry geometry() override { unexpected("geometry"); }
    RetailFxRef rootMovie() override { return w.ref(0); }
    void notifyMouseState(int32_t, int32_t, int32_t) override { unexpected("notifyMouseState"); }
    RetailFxRef topmostEntity(RetailFxRef, float, float) override { unexpected("topmostEntity"); }
    RetailFxMatrix worldMatrix(RetailFxRef) override { unexpected("worldMatrix"); }
    bool isSprite(RetailFxRef) override { return true; }
    bool gotoLabeledFrame(RetailFxRef, const char *) override { unexpected("gotoLabeledFrame"); }
    void gotoFrame(RetailFxRef, int32_t) override { unexpected("gotoFrame"); }
    void setPlayState(RetailFxRef, int32_t) override { unexpected("setPlayState"); }
    int32_t playState(RetailFxRef) override { return 1; }
    bool spriteEnabled(RetailFxRef) override { unexpected("spriteEnabled"); }
    void setSpriteEnabled(RetailFxRef, bool) override { unexpected("setSpriteEnabled"); }
    bool characterMouseFlag(RetailFxRef) override { unexpected("characterMouseFlag"); }
    std::string name(RetailFxRef) override { unexpected("name"); }
    void setCursorMatrix(RetailFxRef, const RetailFxMatrix &) override { unexpected("setCursorMatrix"); }
    std::vector<RetailFxRef> findCharacters(RetailFxRef, const char *, int32_t) override { return {}; }
    void invokeASCallback(RetailFxRef, const char *) override { unexpected("invokeASCallback"); }
    void advance(float, bool) override { unexpected("advance"); }
    void onEvent(RetailFxEvent &) override { unexpected("onEvent"); }
    bool canHandleEvent(RetailFxEvent &) override { unexpected("canHandleEvent"); }
};

struct FakeMenuFX final : RetailMenuFXHost {
    World &w;
    bool logVisible = false;
    explicit FakeMenuFX(World &world) : w(world) {}
    RetailFxRef find(const char *path) override {
        auto it = w.named.find(path);
        if (it == w.named.end())
            it = w.named.emplace(path, 16 + static_cast<int>(w.named.size())).first;
        return w.ref(it->second);
    }
    RetailFxRef parent(RetailFxRef) override { return nullptr; }
    bool visible(RetailFxRef) override { return true; }
    void setVisible(RetailFxRef c, bool v) override {
        if (!logVisible)
            return;
        std::string nm = "?";
        for (const auto &[path, i] : w.named)
            if (w.ref(i) == c)
                nm = path;
        w.log.push_back(nm + format(" %lld", v));
    }
    bool isEditText(RetailFxRef) override { return false; }
    std::optional<std::vector<uint8_t>> resource(const char *) override { return std::nullopt; }
    bool gameLoaded() override { unexpected("gameLoaded"); }
    const char *languageName() override { unexpected("languageName"); }
};

struct FakeMenuHost final : RetailMenuHost {
    std::function<int32_t()> depthOf;
    // OG-351: MenuManager +0xbc for the callers holding the MenuManager (NULL: the base RetailMenuHost's throw).
    RetailMenuFX *fx = nullptr;
    RetailMenuFX &menuFXStack() override { return fx ? *fx : RetailMenuHost::menuFXStack(); }
    int32_t depth() override { return depthOf(); }
    double timeStamp() override { unexpected("timeStamp"); }
    std::vector<int32_t> touches() override { unexpected("touches"); }
    RetailMenuTouch touch(int32_t) override { unexpected("touch"); }
    bool touchInZone(const RetailMenuZone &) override { unexpected("touchInZone"); }
    void clearTouches() override { unexpected("clearTouches"); }
    void updateCursor(const RetailFxCursor &, int32_t) override { unexpected("updateCursor"); }
    void updateMenuFX(int32_t) override { unexpected("updateMenuFX"); }
    int32_t widgetCount() override { unexpected("widgetCount"); }
    bool widgetPresent(int32_t) override { unexpected("widgetPresent"); }
    bool widgetVisible(int32_t) override { unexpected("widgetVisible"); }
    bool widgetCharacterVisible(int32_t) override { unexpected("widgetCharacterVisible"); }
    int32_t widgetCharacterPlayState(int32_t) override { unexpected("widgetCharacterPlayState"); }
    void hideWidgetCharacter(int32_t) override { unexpected("hideWidgetCharacter"); }
    bool tutorialCursorPressed(int32_t) override { unexpected("tutorialCursorPressed"); }
    int32_t optionSettingsDepth() override { unexpected("optionSettingsDepth"); }
    void refreshOptionSettings() override { unexpected("refreshOptionSettings"); }
    void playSound(int32_t) override { unexpected("playSound"); }
    void pushState(const char *) override { unexpected("pushState"); }
    void switchState(const char *) override { unexpected("switchState"); }
    void popState() override { unexpected("popState"); }
    std::string currentStateName() override { unexpected("currentStateName"); }
    void refreshCurrentState() override { unexpected("refreshCurrentState"); }
    RetailFxRef findText(const char *) override { unexpected("findText"); }
    bool textVisible(RetailFxRef) override { unexpected("textVisible"); }
    void setTextVisible(RetailFxRef, bool) override { unexpected("setTextVisible"); }
    void setMenuText(RetailFxRef, const char *, bool) override { unexpected("setMenuText"); }
    std::optional<int32_t> textHeight(RetailFxRef) override { unexpected("textHeight"); }
    std::optional<int32_t> textY(RetailFxRef) override { unexpected("textY"); }
    void setTextY(RetailFxRef, double) override { unexpected("setTextY"); }
    int32_t screenHeight() override { unexpected("screenHeight"); }
    const char *string(int32_t) override { unexpected("string"); }
};

struct MenuRig {
    World world;
    FakeRenderFX renderHost{world};
    FakeMenuFX fxHost{world};
    FakeMenuHost menuHost;
    RetailRenderFX renderFX{renderHost};
    RetailMenuManager manager{menuHost};
    RetailMenuFX menu{renderFX, renderHost, fxHost, manager};
    MenuRig() { menuHost.depthOf = [this] { return menu.depth(); }; }
};

const RetailMenuState::Kind &stateKind(const char *className) {
    for (const auto &kind : retailMenuStateKinds())
        if (std::strcmp(kind.className, className) == 0)
            return kind;
    throw std::logic_error(std::string("no state kind ") + className);
}

void dialogCallees() {
    const RetailMenuWidget::Kind plain{"MenuWidget", "plain", 0x14, {}};
    const auto &kinds = retailMenuWidgetKinds();
    for (const char *cls : {"Menus::Confirm", "Menus::CarRepair", "Menus::CopBribe"}) {
        for (int count : {0, 0x15, 0x16, 0x1c, 0x1d, 32}) {
            MenuRig r;
            for (int i = 0; i < count; ++i)
                r.menu.widgets.push_back(std::make_unique<RetailMenuWidget>(
                    r.menu, i == 0x15 || i == 0x1c ? kinds[static_cast<std::size_t>(i)] : plain));
            RetailMenuState state(r.menu, stateKind(cls));
            const auto hit = [&](std::uint32_t offset, std::int32_t value) -> std::string {
                for (int i = 0; i < count; ++i) {
                    const auto &w = *r.menu.widgets[static_cast<std::size_t>(i)];
                    if (w.kind.size >= offset + 4 && w.word(offset) == value)
                        return std::to_string(i);
                }
                return "none";
            };
            std::vector<std::string> lines;
            try {
                retailMenuDialogSetMessage(r.menu, &state, 0x302b);
                lines.push_back("Menus::Dialog::SetMessage(0x302b) = widget " + hit(0x14, 0x302b));
            } catch (const RetailMenuError &error) {
                require(std::string(error.what()).find("GetWidget") != std::string::npos, error.what());
                lines.push_back("Menus::Dialog::SetMessage(0x302b) = widget none"); // the NULL widget throws
            }
            try {
                retailMenuConfirmPaymentSetPrice(r.menu, -12345);
                lines.push_back("Menus::ConfirmPayment::SetPrice(-12345) = widget " + hit(0x1c, -12345));
            } catch (const RetailMenuError &error) {
                require(std::string(error.what()).find("0x2e8529") != std::string::npos, error.what());
                lines.push_back("Menus::ConfirmPayment::SetPrice(-12345) = widget none");
            }
            const auto expected = original(std::string(cls) + format(" widgets %lld", count));
            for (int byte : {0, 1, 0x80}) {
                state.setByte(0x6c, static_cast<uint8_t>(byte));
                const bool yes = retailMenuConfirmConfirmed(&state);
                // The original returns the byte (ldrb); its callers test it against 0.
                const std::string prefix = format("Menus::Confirm::Confirmed +0x6c %lld = ", byte);
                std::string row;
                for (const auto &line : expected)
                    if (line.rfind(prefix, 0) == 0)
                        row = line;
                require(!row.empty() && (std::stoi(row.substr(prefix.size())) != 0) == yes, "Confirmed: " + row);
                lines.push_back(row);
            }
            compare(std::string(cls) + format(" widgets %lld", count), lines);
        }
    }
    // A state without a Dialog GetWidget (Menus::Map vt+0x3c) and the NULL states throw.
    MenuRig r;
    RetailMenuState map(r.menu, stateKind("Menus::Map"));
    bool threw = false;
    try {
        retailMenuDialogSetMessage(r.menu, &map, 1);
    } catch (const RetailMenuError &) {
        threw = true;
    }
    require(threw, "SetMessage on Menus::Map throws");
    threw = false;
    try {
        retailMenuConfirmConfirmed(nullptr);
    } catch (const RetailMenuError &) {
        threw = true;
    }
    require(threw, "Confirmed on NULL throws");
}

// OG-351: GSBustedMenu's MenuManager calls over a MenuManager whose +0xbc is the MenuFX stack
// (retail_gs_busted_menu.h): getState("CopBribe") then Menus::Dialog::SetMessage / ConfirmPayment::SetPrice on
// widget 0x1c (GSBustedMenu::ctor 0x2e0fb5), getState("CopBribe") ->Menus::Confirm::Confirmed (+0x6c, update
// 0x2e11a5), hideTexts / showTexts (RenderFX::SetVisible("Texts")). The widget rows match the original
// Menus::CopBribe execution compared in dialogCallees.
void bustedMenuCalls() {
    const RetailMenuWidget::Kind plain{"MenuWidget", "plain", 0x14, {}};
    const auto &kinds = retailMenuWidgetKinds();
    MenuRig r;
    r.menuHost.fx = &r.menu;
    for (int i = 0; i < 0x1d; ++i)
        r.menu.widgets.push_back(std::make_unique<RetailMenuWidget>(
            r.menu, i == 0x15 || i == 0x1c ? kinds[static_cast<std::size_t>(i)] : plain));
    const auto throws = [](const std::function<void()> &f) {
        try {
            f();
        } catch (const RetailMenuError &) {
            return true;
        }
        return false;
    };
    // No "CopBribe" state: MenuManager::getState is NULL, which both originals call through.
    require(throws([&] { retailGSBustedMenuSetBribeDialog(r.manager, 0x305f, 1500); }) &&
                throws([&] { (void)retailGSBustedMenuBribeConfirmed(r.manager); }),
            "GSBustedMenu's CopBribe calls without the CopBribe state throw");
    r.menu.states.push_back(std::make_unique<RetailMenuState>(r.menu, stateKind("Menus::CopBribe")));
    retailGSBustedMenuSetBribeDialog(r.manager, 0x305f, -7);
    const auto &dialog = *r.menu.widgets[0x1c];
    require(dialog.word(0x14) == 0x305f && dialog.word(0x1c) == -7 && r.menu.widgets[0x15]->word(0x14) != 0x305f,
            "SetMessage(0x305f) and SetPrice(-7) reach CopBribe's widget 0x1c (+0x14 / +0x1c)");
    auto *bribe = r.menu.getState("CopBribe");
    for (int byte : {0, 1, 0x80}) {
        bribe->setByte(0x6c, static_cast<uint8_t>(byte));
        require(retailGSBustedMenuBribeConfirmed(r.manager) == (byte != 0), "Menus::Confirm::Confirmed is +0x6c != 0");
    }
    r.fxHost.logVisible = true;
    r.world.log.clear();
    retailMenuHideTexts(r.manager);
    retailMenuShowTexts(r.manager);
    require(r.world.log == std::vector<std::string>{"Texts 0", "Texts 1"},
            "MenuManager::hideTexts / showTexts are RenderFX::SetVisible(\"Texts\", false / true)");
    // OG-562: RetailGSBustedMenuMenuManagerHost answers the same six callees over the MenuManager its host names.
    struct ManagerHost final : RetailGSBustedMenuMenuManagerHost {
        RetailMenuManager &manager;
        std::vector<std::string> reached;
        explicit ManagerHost(RetailMenuManager &m) : manager(m) {}
        void clearTouchScreen() override {}
        void pauseScripts() override {}
        void resumeScripts() override {}
        void hideHud() override {}
        void showHud() override {}
        std::int32_t keepWeaponsWhenBustedCost() override { return 0; }
        void lockAllWeapons() override {}
        void playSound(std::int32_t) override {}
        void subPlayerCash(std::int32_t) override {}
        void clearPlayerContextArmor() override {}
        void popApplicationState() override {}

      protected:
        RetailMenuManager &bribeMenuManager(const char *callee) override {
            reached.push_back(callee);
            return manager;
        }
    } managerHost(r.manager);
    RetailGSBustedMenuHost &bustedHost = managerHost;
    bustedHost.setBribeDialog(0x305f, 2750);
    bribe->setByte(0x6c, 1);
    const bool confirmed = bustedHost.bribeConfirmed();
    r.world.log.clear();
    bustedHost.hideMenuTexts();
    bustedHost.showMenuTexts();
    require(dialog.word(0x14) == 0x305f && dialog.word(0x1c) == 2750 && confirmed && bustedHost.menuDepth() == 0 &&
                r.world.log == std::vector<std::string>{"Texts 0", "Texts 1"},
            "RetailGSBustedMenuMenuManagerHost: SetMessage / SetPrice on widget 0x1c, Confirmed, getDepth, Texts");
    bribe->setByte(0x6c, 0);
    require(!bustedHost.bribeConfirmed(), "RetailGSBustedMenuMenuManagerHost::bribeConfirmed reads +0x6c 0");
    require(managerHost.reached ==
                std::vector<std::string>{"MenuManager::getState 0x2e4229", "MenuManager::getState 0x2e4229",
                                         "MenuManager::hideTexts 0x2e4185", "MenuManager::showTexts 0x2e4161",
                                         "MenuManager::getDepth 0x2e465d", "MenuManager::getState 0x2e4229"},
            "RetailGSBustedMenuMenuManagerHost names each original MenuManager call it reaches");
    // A MenuManager host without the MenuFX stack throws (the base RetailMenuHost::menuFXStack).
    MenuRig bare;
    bare.menu.states.push_back(std::make_unique<RetailMenuState>(bare.menu, stateKind("Menus::CopBribe")));
    require(throws([&] { retailGSBustedMenuSetBribeDialog(bare.manager, 0x305f, 1); }) &&
                throws([&] { (void)retailGSBustedMenuBribeConfirmed(bare.manager); }),
            "GSBustedMenu's CopBribe calls without MenuManager +0xbc throw");
}

void managerCallees() {
    struct Case {
        const char *title;
        int depth;
        bool found;
        int current; // 0 none, 1 A, 2 B
    };
    for (const auto &k : {Case{"found, current", 2, true, 1}, Case{"found, other current", 1, true, 2},
                          Case{"none, empty stack", 0, false, 0}, Case{"none, current", 3, false, 1}}) {
        MenuRig r;
        r.fxHost.logVisible = true;
        const RetailMenuState::Kind kindA{"Test::A", "A", 0x68, {}, {}}, kindB{"Test::B", "B", 0x68, {}, {}};
        r.menu.registerState(std::make_unique<RetailMenuState>(r.menu, kindA), "A");
        r.menu.registerState(std::make_unique<RetailMenuState>(r.menu, kindB), "B");
        RetailMenuState *a = r.menu.getState("A"), *b = r.menu.getState("B");
        // The stack: depth entries, the current one on top (the oracle's getDepth / GetCurrentState).
        for (int i = 0; i < k.depth; ++i)
            r.menu.stack.push_back(i + 1 == k.depth ? (k.current == 1 ? a : b) : b);
        r.world.log.clear();
        const char *lookup = k.found ? "A" : "None"; // GetState(name) of the oracle's configured result
        std::vector<std::string> lines;
        const auto translate = [&] {
            for (auto &line : r.world.log) {
                if (line == "A 0" || line == "A 1" || line == "B 0" || line == "B 1")
                    lines.push_back(line.substr(0, 1) + " character vt+0x144(" + line.substr(2) + ")");
                else if (line == "Texts 0" || line == "Texts 1")
                    lines.push_back("RenderFX::SetVisible(Texts, " + line.substr(6) + ")");
                else
                    lines.push_back("unexpected " + line);
            }
            r.world.log.clear();
        };
        auto *got = retailMenuGetState(r.menu, lookup);
        lines.push_back("MenuFX::GetState(CarRepair)");
        lines.push_back(std::string("getState = ") + (got == a ? "A" : got == b ? "B" : "NULL"));
        // isCurrentState: a NULL GetState equals an empty stack's NULL current state.
        const bool current = retailMenuIsCurrentState(r.menu, lookup);
        lines.push_back("MenuFX::GetState(BlockingTutorial)");
        lines.push_back("MenuFX::GetCurrentState");
        lines.push_back(format("isCurrentState = %lld", current));
        for (int v : {0, 1}) {
            lines.push_back(format("MenuManager::getDepth = %lld", k.depth));
            if (k.depth > 0)
                lines.push_back("MenuFX::GetCurrentState");
            retailMenuTopSetVisible(r.menu, v != 0);
            translate();
            lines.push_back(format("topSetVisible(%lld) done", v));
        }
        retailMenuShowTexts(r.menu);
        retailMenuHideTexts(r.menu);
        translate();
        compare(std::string("MenuManager over MenuFX, ") + k.title, lines);
        // OG-305: the MenuManager overloads resolve +0xbc through RetailMenuHost::menuFXStack; this host has
        // none, so they throw naming the original before any RenderFX call.
        r.world.log.clear();
        for (const bool show : {true, false}) {
            std::string error;
            try {
                show ? retailMenuShowTexts(r.manager) : retailMenuHideTexts(r.manager);
            } catch (const RetailMenuError &e) {
                error = e.what();
            }
            const char *symbol = show ? "MenuManager::showTexts 0x2e4161" : "MenuManager::hideTexts 0x2e4185";
            require(error.find(symbol) != std::string::npos &&
                        error.find("RetailMenuHost::menuFXStack") != std::string::npos,
                    std::string("unbound MenuManager +0xbc throws naming ") + symbol + ": " + error);
        }
        require(r.world.log.empty(), "an unbound MenuManager +0xbc reaches no RenderFX call");
    }
}
} // namespace

int main() {
    try {
        statics();
        inGameMenu();
        captionClosedInTheFade();
        shops();
        carRepair();
        fade();
        applicationStates();
        dialogCallees();
        managerCallees();
        bustedMenuCalls();
        std::set<std::string> sections;
        for (const auto &row : originalRows)
            sections.insert(row.section);
        for (const auto &section : sections)
            require(compared.count(section) == 1, "Original section not compared: " + section);
        std::cout << "retail_gs_menus: " << compared.size() << " original sections, " << checks << " checks\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_gs_menus: " << error.what() << "\n";
        return 1;
    }
}
