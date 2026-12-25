// OG-121 WantedLevelManager and WantedMeter tests. Every expectation in retail_wanted_original.inc is
// a trace of the original libsanangeles.so code executed under unicorn
// (port/build/reviews/OG-121/tools/og121_oracle.py, WANTED.md).
#include "retail_wanted.h"
#include "retail_hud.h"
#include "retail_hud_test_input.h"
#include "retail_mission.h"
#include "retail_wanted_test_host.h"
#include "filesystem.h"
#include "IFileStream.h"

#include <array>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OriginalWantedStep {
    int32_t op, a, b;
    std::vector<std::array<int32_t, 3>> calls; // kind, a, b
    std::array<int32_t, 8> fields;             // +8 .. +36
    std::array<uint64_t, 4> timers;            // +40, +48, +56, +64 (double bits)
    std::array<int32_t, 8> tail;               // +72, +76, +77, +78, +79, s_bTuto, meter +76, meter +80
};
struct OriginalMeterFrame {
    int32_t level;
    std::array<std::array<uint32_t, 2>, 5> stars; // AnimObject +16 animation, +20 frame bits
    std::vector<std::array<int32_t, 4>> paints;   // PaintFrame frame, x, y, flags
};
struct OriginalMeterCase {
    int32_t visible, cops;
    uint32_t flags;
    int32_t frame;
    uint32_t level, timer;
    std::array<uint32_t, 4> region;
    std::array<std::array<uint32_t, 3>, 5> stars; // animation, frame bits, frameLimit
    std::vector<OriginalMeterFrame> frames;
};
#include "retail_wanted_original.inc"

enum Op { ctor, player, npc, vehicle, other, update, store, lockOp, unlockOp, restore, reset, clean, set, process,
          context, tuto, cinematic, armed, raw };
enum Kind { raise = 1, attach, detach, tutorialIds, pushTutorial, recordLevel, recordEscaped, print };

int checks = 0;

void require(bool ok, const std::string& what)
{
    if (!ok) throw std::runtime_error(what);
}

uint64_t bits(double v)
{
    uint64_t out;
    std::memcpy(&out, &v, sizeof out);
    return out;
}
uint32_t bits(float v)
{
    uint32_t out;
    std::memcpy(&out, &v, sizeof out);
    return out;
}

struct RecordingHost final : RetailWantedHost {
    std::vector<std::array<int32_t, 3>> calls;
    uint32_t meterLevel = 0, meterTimer = 0;
    bool cinematicState = false, armedState = false;
    int32_t contextWord = 0;
    void raise(int32_t id) override { calls.push_back({Kind::raise, id, 0}); }
    void attach(int32_t id) override { calls.push_back({Kind::attach, id, 1}); }
    void detach(int32_t id) override { calls.push_back({Kind::detach, id, 1}); }
    void meterSetWantedLevel(uint32_t v) override { if (v <= 5) meterLevel = v; }
    void meterResetTimer() override { meterTimer = 0; }
    void meterSetTimer(uint32_t v) override { meterTimer = v; }
    bool inCinematic() override { return cinematicState; }
    bool scriptTutorialsArmed() override { return armedState; }
    void showWantedTutorial(int32_t title, int32_t text) override
    {
        calls.push_back({tutorialIds, title, text});
        calls.push_back({pushTutorial, 1, 0});
    }
    int32_t playerContextWord() override { return contextWord; }
    void recordWantedLevel(int32_t l) override { calls.push_back({recordLevel, l, 0}); }
    void recordBadgesEscaped(int32_t n) override { calls.push_back({recordEscaped, n, 0}); }
    void copCountMessage(int32_t kind, int32_t count) override { calls.push_back({print, kind, count}); }
};

std::string where(size_t script, size_t step) { return "script " + std::to_string(script) + " step " + std::to_string(step); }

// Every scripted sequence of events, updates and script commands, step by step.
void managerScripts()
{
    for (size_t si = 0; si < originalWantedScripts.size(); ++si) {
        RetailWantedLevelManager m;
        RecordingHost h;
        const auto& steps = originalWantedScripts[si];
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto& s = steps[i];
            h.calls.clear();
            switch (s.op) {
            case ctor: m = {}; m.construct(h); break;
            case player: m.onEvent({retailWantedEvPlayer, s.a, 0}, h); break;
            case npc: m.onEvent({retailWantedEvNpc, s.a, s.b}, h); break;
            case vehicle: m.onEvent({retailWantedEvNpcVehicle, s.a, 0}, h); break;
            case other: m.onEvent({s.a, s.b, 0}, h); break;
            case update: m.update(double(s.a), h); break;
            case store: m.storeWantedLevel(); break;
            case lockOp: m.lock(s.a); break;
            case unlockOp: m.unlock(); break;
            case restore: m.restoreWantedLevel(h); break;
            case reset: m.resetWantedLevel(h); break;
            case clean: m.clean(h); break;
            case set: m.scriptSetWantedLevel(s.a, h); break;
            case process: m.processWantedLevel(h); break;
            case raw: m.level = s.a; break;
            case context: h.contextWord = s.a; break;
            case tuto: m.tutorialShown = s.a != 0; break;
            case cinematic: h.cinematicState = s.a != 0; break;
            case armed: h.armedState = s.a != 0; break;
            default: throw std::runtime_error("unknown op");
            }
            const auto w = where(si, i);
            require(h.calls == s.calls, w + ": callee sequence differs");
            const std::array<int32_t, 8> fields{m.level, m.previousLevel, m.crimeCount, m.assaultCount, m.savedLevel,
                                                m.savedPreviousLevel, m.savedCrimeCount, m.savedAssaultCount};
            require(fields == s.fields, w + ": fields +8..+36 differ");
            const std::array<uint64_t, 4> timers{bits(m.escapeDelayMs), bits(m.blinkDelayMs), bits(m.escapeElapsedMs),
                                                 bits(m.blinkElapsedMs)};
            require(timers == s.timers, w + ": timers +40..+64 differ");
            const std::array<int32_t, 8> tail{m.copCount, m.startEscape, m.escaping, m.blinking, m.locked,
                                              m.tutorialShown, int32_t(h.meterLevel), int32_t(h.meterTimer)};
            require(tail == s.tail, w + ": +72..+79, s_bTutoWantedLevel or WantedMeter differ");
            // SpawnPoint::spawn's cop limit is WantedLevelManager+8.
            require(m.copLimit() == s.fields[0], w + ": SpawnPoint cop limit differs");
            ++checks;
        }
    }
}

// OG-736: who clears and who brings back the wanted level when the player dies in a mission title. The expected values are
// the original WantedLevelManager code's under unicorn (MISSIONS.md "OG-736"): the intro scene's CinematicStart (setState(1))
// stores the level before PlayerTest::Respawn clears it, and Script::rewind's setState(3) restores it after the Respawn. A
// Respawn with no scene stored leaves 0.
void titleDeathOrder()
{
    struct Step { const char* name; std::array<int32_t, 5> expected; }; // level, previous, saved, locked, meter
    const auto run = [](const char* title, bool sceneStartsFirst, const std::vector<Step>& steps) {
        RetailWantedLevelManager m;
        RecordingHost h;
        h.cinematicState = true; // no wanted level tutorial
        const auto begin = [&] { m.storeWantedLevel(); m.resetWantedLevel(h); m.lock(0); };
        const auto end = [&] { m.unlock(); m.restoreWantedLevel(h); };
        const auto respawn = [&] { m.level = 0; m.processWantedLevel(h); };
        std::vector<std::function<void()>> actions{[&] { m.resetWantedLevel(h); }, [&] { m.level = 2; m.processWantedLevel(h); }};
        if (sceneStartsFirst) actions.push_back(begin);
        actions.push_back(respawn);
        if (sceneStartsFirst) actions.push_back(end);
        actions.push_back(begin);
        actions.push_back(end);
        require(actions.size() == steps.size(), std::string(title) + ": step count");
        for (size_t i = 0; i < steps.size(); ++i) {
            actions[i]();
            const std::array<int32_t, 5> now{m.level, m.previousLevel, m.savedLevel, m.locked, int32_t(h.meterLevel)};
            require(now == steps[i].expected, std::string(title) + ": " + steps[i].name + " differs");
            ++checks;
        }
    };
    run("OG-736 death in a title, the scene started before the Respawn", true,
        {{"Mission::start", {0, 0, 0, 0, 0}}, {"level 2", {2, 0, 0, 0, 2}}, {"the scene's CinematicStart", {0, 0, 2, 1, 0}},
         {"Respawn", {0, 0, 2, 1, 0}}, {"Script::rewind", {2, 0, 2, 0, 2}}, {"script 91's CinematicStart", {0, 0, 2, 1, 0}},
         {"script 91's CinematicEnd", {2, 0, 2, 0, 2}}});
    run("OG-736 death in a title, no scene started", false,
        {{"Mission::start", {0, 0, 0, 0, 0}}, {"level 2", {2, 0, 0, 0, 2}}, {"Respawn", {0, 0, 0, 0, 2}},
         {"script 91's CinematicStart", {0, 0, 0, 1, 0}}, {"script 91's CinematicEnd", {0, 0, 0, 0, 0}}});
}

// RetailWantedState drives the same manager: the original scripts made only of level stores, updates
// and category-3 EvNPC arrivals/removals (the native pursuer count) replay through it.
void wantedStateScripts()
{
    size_t replayed = 0;
    for (size_t si = 0; si < originalWantedScripts.size(); ++si) {
        const auto& steps = originalWantedScripts[si];
        bool eligible = true;
        for (const auto& s : steps)
            eligible = eligible && (s.op == ctor || s.op == tuto || s.op == set || s.op == update ||
                                    (s.op == npc && s.b == 3 && (s.a == 18 || s.a == 19)));
        if (!eligible) continue;
        RetailWantedState state;
        RetailWantedTestHost host;
        state.bindHost(&host);
        unsigned pursuers = 0;
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto& s = steps[i];
            const auto w = "wanted state " + where(si, i);
            host.raised.clear();
            const auto before = state.level();
            bool dropped = false;
            if (s.op == ctor) {
                state = RetailWantedState{};
                state.bindHost(&host);
            }
            else if (s.op == tuto) state.manager().tutorialShown = s.a != 0;
            else if (s.op == set) state.setLevel(s.a);
            else if (s.op == update) dropped = state.update(double(s.a));
            else state.setPursuers(s.a == 18 ? ++pursuers : --pursuers);
            std::vector<int32_t> raised;
            for (const auto& c : s.calls)
                if (c[0] == raise) raised.push_back(c[1]);
            require(host.raised == raised, w + ": raised events differ");
            require(state.level() == s.fields[0] && state.beingPursued() == (s.tail[0] > 0) &&
                        state.escaping() == (s.tail[3] != 0),
                    w + ": level, pursuit or blink phase differs");
            require(host.meterLevel == uint32_t(s.tail[6]) && host.meterTimer == uint32_t(s.tail[7]),
                    w + ": WantedMeter level or timer differs");
            require(dropped == (s.op == update && s.fields[0] < before), w + ": drop result differs");
            ++checks;
        }
        ++replayed;
    }
    require(replayed >= 4, "too few RetailWantedState replays");
}

// OG-219: a RetailWantedState without a bound host has no callee owner: every entry point that
// reaches a WantedLevelManager callee throws instead of answering.
void unboundState()
{
    RetailWantedState state;
    const auto throwsUnbound = [&](auto body) {
        try {
            body();
        } catch (const std::logic_error& error) {
            return std::string(error.what()).rfind("unbound host: ", 0) == 0;
        }
        return false;
    };
    require(throwsUnbound([&] { state.setLevel(1); }), "unbound setLevel did not throw");
    require(throwsUnbound([&] { state.update(1.0); }), "unbound update did not throw");
    require(throwsUnbound([&] { state.resetWantedLevel(); }), "unbound resetWantedLevel did not throw");
    require(throwsUnbound([&] { state.onEvent({retailWantedEvPlayer, 0, 0}); }), "unbound onEvent did not throw");
    require(state.level() == 0, "an unbound call changed WantedLevelManager +8");
    checks += 5;
}

// OG-162: the production binding path. A RetailWantedState bound to an external host (bindHost)
// replays every original script through its own entry points (onEvent, update, resetWantedLevel,
// setLevel) and issues the original callee sequence to that host.
void boundStateScripts()
{
    for (size_t si = 0; si < originalWantedScripts.size(); ++si) {
        RetailWantedState state;
        RecordingHost h;
        state.bindHost(&h);
        auto& m = state.manager();
        const auto& steps = originalWantedScripts[si];
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto& s = steps[i];
            h.calls.clear();
            switch (s.op) {
            case ctor: m = {}; m.construct(state.host()); break;
            case player: state.onEvent({retailWantedEvPlayer, s.a, 0}); break;
            case npc: state.onEvent({retailWantedEvNpc, s.a, s.b}); break;
            case vehicle: state.onEvent({retailWantedEvNpcVehicle, s.a, 0}); break;
            case other: state.onEvent({s.a, s.b, 0}); break;
            case update: state.update(double(s.a)); break;
            case store: m.storeWantedLevel(); break;
            case lockOp: m.lock(s.a); break;
            case unlockOp: m.unlock(); break;
            case restore: m.restoreWantedLevel(state.host()); break;
            case reset: state.resetWantedLevel(); break;
            case clean: m.clean(state.host()); break;
            case set: state.setLevel(s.a); break;
            case process: m.processWantedLevel(state.host()); break;
            case raw: m.level = s.a; break;
            case context: h.contextWord = s.a; break;
            case tuto: m.tutorialShown = s.a != 0; break;
            case cinematic: h.cinematicState = s.a != 0; break;
            case armed: h.armedState = s.a != 0; break;
            default: throw std::runtime_error("unknown op");
            }
            const auto w = "bound state " + where(si, i);
            require(h.calls == s.calls, w + ": callee sequence differs");
            require(state.level() == s.fields[0] && m.copCount == s.tail[0] && int32_t(h.meterLevel) == s.tail[6] &&
                        int32_t(h.meterTimer) == s.tail[7],
                    w + ": level, cops or WantedMeter differ");
            ++checks;
        }
    }
}

void meterCases(const RetailSprite& sprite)
{
    for (size_t ci = 0; ci < originalMeterCases.size(); ++ci) {
        const auto& c = originalMeterCases[ci];
        const auto w = "meter case " + std::to_string(ci);
        RetailHudWantedMeter meter(sprite, 1);
        require(meter.flags == c.flags && meter.frame == c.frame && meter.wantedLevel == c.level &&
                    meter.timer == c.timer, w + ": constructor fields differ");
        for (size_t k = 0; k < 4; ++k) require(bits(meter.touchRegion[k]) == c.region[k], w + ": touch region differs");
        for (size_t k = 0; k < 5; ++k)
            require(uint32_t(meter.stars[k].animation) == c.stars[k][0] && bits(meter.stars[k].frame) == c.stars[k][1] &&
                        uint32_t(meter.stars[k].frameLimit) == c.stars[k][2],
                    w + ": constructor star differs");
        if (c.visible) meter.show();
        else meter.flags &= ~1u;
        for (size_t fi = 0; fi < c.frames.size(); ++fi) {
            const auto& f = c.frames[fi];
            const auto wf = w + " frame " + std::to_string(fi);
            meter.update(sprite, c.cops);
            RetailHudDrawList out;
            meter.draw2d(sprite, f.level, out);
            for (size_t k = 0; k < 5; ++k)
                require(uint32_t(meter.stars[k].animation) == f.stars[k][0] && bits(meter.stars[k].frame) == f.stars[k][1],
                        wf + ": star animation state differs");
            require(out.size() == f.paints.size(), wf + ": draw count differs");
            for (size_t k = 0; k < out.size(); ++k) {
                const auto& p = f.paints[k];
                require(out[k].op == RetailHudCommand::Op::paintFrame && out[k].frame == p[0] && out[k].x == p[1] &&
                            out[k].y == p[2] && out[k].flags == p[3] && !out[k].tinted && !out[k].transformed,
                        wf + ": draw command differs");
            }
            ++checks;
        }
    }
}

// CHudManager registration: the WantedMeter draws in the +164 drawable slot from the frame's
// WantedLevelManager +8/+72, and shows/hides with the walking and driving HUD bit 14.
void hudIntegration(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    // OG-141b: Cash::draw2d 0x327be9 now paints through StringManager::formatAmount (the oracle rig's input).
    RetailHudOracleInput input;
    hud.bindInput(&input);
    require(!hud.componentVisible(hudWanted), "WantedMeter visible before show");
    hud.show();
    require(hud.componentVisible(hudWanted), "walking HUD did not show the WantedMeter");
    RetailHud::Frame frame;
    frame.wantedLevel = 3;
    frame.wantedCopCount = 2;
    std::vector<RetailHudText> texts;
    hud.update(frame, texts);
    RetailHudDrawList stars;
    hud.wanted.draw2d(sprite, 3, stars);
    require(stars.size() == 3, "WantedMeter did not draw three stars");
    const auto all = hud.draw(frame);
    size_t found = 0;
    for (size_t i = 0; i + stars.size() <= all.size(); ++i)
        if (std::equal(stars.begin(), stars.end(), all.begin() + std::ptrdiff_t(i))) ++found;
    for (const auto& c : all)
        require(!(c.op == RetailHudCommand::Op::external && c.component == hudWanted), "WantedMeter still external");
    require(found == 1, "HUD draw list does not hold the WantedMeter stars once");
    hud.hide();
    require(!hud.componentVisible(hudWanted), "hide kept the WantedMeter");
    checks += 4;
}

RetailSprite loadSprite(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        managerScripts();
        titleDeathOrder();
        wantedStateScripts();
        boundStateScripts();
        unboundState();
        std::cout << "Original WantedLevelManager checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            meterCases(sprite);
            hudIntegration(sprite);
            std::cout << "Original WantedMeter sprite-driven checks passed (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
