// OG-219 (cluster K32): the production RetailWorldWantedHost and RetailWorldDriveWellVehicles.
//
// The wanted host replays the original WantedLevelManager traces (retail_wanted_original.inc: the
// libsanangeles.so WantedLevelManager.cpp text executed under unicorn by
// port/build/reviews/OG-121/tools/og121_oracle.py) through RetailWantedState bound to the production
// host over its native owners: a real RetailEventManager (raise / attach / detach with the
// WantedLevelManager receiver), the K11 RetailWorldHud's RetailHud WantedMeter (+76 level, +80 timer:
// meterResetTimer / meterSetWantedLevel / meterSetTimer), the K13 RetailWorldAchievements over the
// retail achievement catalogue (stats 26 and 22), the tutorial owners and the printf sink. Each
// step's raised events, tutorial calls and cop-count printf calls (in order), the attached ids, the
// WantedMeter words, the achievement stats and the manager fields must equal the original's.
// OG-241: world_host_wanted_tutorial_original.inc reruns the same harness with ScriptManager +78 = 1
// (production's ScriptManager::ScriptManager store), so _processWantedLevel's armed tutorial branch
// (setTutorialIds(0x3080, 0x3081) / pushState<GSBlockingTutorial>) is compared against the original.
#include "world_host_wanted.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_hud.h"
#include "world_host_achievements.h"
#include "world_host_hud.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <new>
#include <set>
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
    std::array<std::array<uint32_t, 2>, 5> stars;
    std::vector<std::array<int32_t, 4>> paints;
};
struct OriginalMeterCase {
    int32_t visible, cops;
    uint32_t flags;
    int32_t frame;
    uint32_t level, timer;
    std::array<uint32_t, 4> region;
    std::array<std::array<uint32_t, 3>, 5> stars;
    std::vector<OriginalMeterFrame> frames;
};
#include "retail_wanted_original.inc"
#include "world_host_wanted_tutorial_original.inc"

enum Op { ctor, player, npc, vehicle, other, update, store, lockOp, unlockOp, restore, reset, clean, set, process,
          context, tuto, cinematic, armed, raw };
enum Kind { raise = 1, attach, detach, tutorialIds, pushTutorial, recordLevel, recordEscaped, print };

int checks = 0;

void require(bool ok, const std::string &what) {
    if (!ok) throw std::runtime_error(what);
}

uint64_t bits(double v) {
    uint64_t out;
    std::memcpy(&out, &v, sizeof out);
    return out;
}

using Calls = std::vector<std::array<int32_t, 3>>;

// The WantedLevelManager's IEventReceiver: the original scripts never deliver an event through the
// EventManager (onEvent is driven directly), so a delivery is a failure.
struct ManagerReceiver final : RetailEventReceiver {
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        throw std::runtime_error("EventManager delivered event " + std::to_string(event.eventId()) +
                                 " to the WantedLevelManager");
    }
};
// The EvWantedLevelChanged / EvWantedEscaped listener: what EventManager::raise delivered, in order.
struct RaiseListener final : RetailEventReceiver {
    Calls *calls = nullptr;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        calls->push_back({raise, event.eventId(), 0});
    }
};

struct Session final : RetailWorldWantedSession {
    RetailEventManager manager;
    ManagerReceiver receiver;
    bool cinematicState = false;
    bool tutorials = true; // ScriptManager +0x4e (the K29 owner's byte; ctor 0x33cfc6 stores 1)
    int32_t contextWord = 0;
    RetailEventManager &events() override { return manager; }
    RetailEventReceiver &wantedReceiver() override { return receiver; }
    bool inCinematic() override { return cinematicState; }
    bool scriptTutorialsArmed() override { return tutorials; }
    std::int32_t playerContext() override { return contextWord; }
};

struct Tutorial final : RetailWorldWantedTutorial {
    Calls *calls = nullptr;
    void setTutorialIds(std::int32_t first, std::int32_t second) override {
        calls->push_back({tutorialIds, first, second});
    }
    void pushBlockingTutorial() override { calls->push_back({pushTutorial, 1, 0}); }
};

struct NoPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override {
        throw std::runtime_error("the WantedLevelManager reached CDrivingHud::show");
    }
};
struct NoControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { throw std::runtime_error("the WantedLevelManager reached AnalogStick"); }
    void enableAccelerometer() override { throw std::runtime_error("the WantedLevelManager reached the accelerometer"); }
    void disableAccelerometer() override { throw std::runtime_error("the WantedLevelManager reached the accelerometer"); }
};

int32_t printKind(const char *format) {
    for (int32_t k = 0; k < 4; ++k)
        if (format == retailWantedCopCountFormats[k]) return k;
    throw std::runtime_error(std::string("unknown printf format ") + format);
}

// The ids the WantedLevelManager receiver is attached for, after the pending queues are applied.
std::set<int32_t> attachedIds(RetailEventManager &manager, RetailEventReceiver &receiver) {
    manager.refresh();
    std::set<int32_t> out;
    for (int32_t g = 0; g < manager.groupCount(); ++g)
        for (auto *r : manager.receivers(g))
            if (r == &receiver) out.insert(manager.groupEventId(g));
    return out;
}

// ScriptManager +78 is 1 in production (ScriptManager::ScriptManager 0x33cfb9) and 0 in the oracle's
// zeroed ScriptManager until an `armed` step. A script replays when the difference cannot reach
// _processWantedLevel's tutorial branch: every step run while the oracle's +78 was 0 starts with
// s_bTutoWantedLevel set (or is the ctor / s_bTuto store itself), and no step clears +78.
bool replayable(const std::vector<OriginalWantedStep> &steps) {
    bool oracleArmed = false, shown = false;
    for (const auto &s : steps) {
        if (s.op == armed) {
            if (!s.a) return false;
            oracleArmed = true;
        } else if (s.op != ctor && s.op != tuto && !oracleArmed && !shown) {
            return false;
        }
        shown = s.tail[5] != 0;
    }
    return true;
}

// Replays one original script through the production host. Returns the number of steps in which the
// host showed the wanted tutorial (each already checked against the original's ordered calls).
size_t replayScript(const std::vector<OriginalWantedStep> &steps, const std::string &name, RetailWorldHud &hud,
                    RetailAchievementState &achievementState) {
    size_t shownSteps = 0;
    Session session;
    Calls calls;
    RaiseListener listener;
    listener.calls = &calls;
    session.manager.attach(retailWantedEvLevelChanged, &listener);
    session.manager.attach(retailWantedEvEscaped, &listener);
    Tutorial tutorial;
    tutorial.calls = &calls;
    RetailWorldAchievements achievements{achievementState};
    hud.hud().wanted.wantedLevel = 0;
    hud.hud().wanted.timer = 0;
    RetailWorldWantedHost host{RetailWorldWantedOwners{
        session, hud, achievements, tutorial,
        [&](const char *format, std::int32_t count) { calls.push_back({print, printKind(format), count}); }}};
    RetailWantedState state;
    state.bindHost(&host);
    auto &m = state.manager();
    std::set<int32_t> expectedAttached;
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto &s = steps[i];
        calls.clear();
        const auto stat26 = achievementState.stat(26), stat22 = achievementState.stat(22);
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
        case context: session.contextWord = s.a; break;
        case tuto: m.tutorialShown = s.a != 0; break;
        case cinematic: session.cinematicState = s.a != 0; break;
        case armed: break; // production ScriptManager +78 is already 1
        default: throw std::runtime_error("unknown op");
        }
        const auto w = name + " step " + std::to_string(i);
        // The ordered callees observed through the owners: raise, tutorial, printf.
        Calls ordered;
        int32_t lastLevel = stat26, escaped = 0;
        for (const auto &c : s.calls) {
            if (c[0] == raise || c[0] == tutorialIds || c[0] == pushTutorial || c[0] == print) ordered.push_back(c);
            if (c[0] == attach) expectedAttached.insert(c[1]);
            if (c[0] == detach) expectedAttached.erase(c[1]);
            if ((c[0] == attach || c[0] == detach) && c[2] != 1)
                throw std::runtime_error(w + ": the original attached another receiver");
            if (c[0] == recordLevel) lastLevel = c[1];
            if (c[0] == recordEscaped) escaped += c[1];
        }
        require(calls == ordered, w + ": raise / tutorial / printf sequence differs");
        require(attachedIds(session.manager, session.receiver) == expectedAttached,
                w + ": EventManager attach / detach of the WantedLevelManager differs");
        require(achievementState.stat(26) == lastLevel,
                w + ": AchievementManager::recordWantedLevel (stat 26) differs");
        require(achievementState.stat(22) == static_cast<int32_t>(static_cast<uint32_t>(stat22) +
                                                                   static_cast<uint32_t>(escaped)),
                w + ": AchievementManager::recordBadgesEscaped (stat 22) differs");
        require(hud.hud().wanted.wantedLevel == uint32_t(s.tail[6]) && hud.hud().wanted.timer == uint32_t(s.tail[7]),
                w + ": CHudManager +164 WantedMeter +76 / +80 differs");
        const std::array<int32_t, 8> fields{m.level, m.previousLevel, m.crimeCount, m.assaultCount,
                                            m.savedLevel, m.savedPreviousLevel, m.savedCrimeCount,
                                            m.savedAssaultCount};
        require(fields == s.fields, w + ": fields +8..+36 differ");
        const std::array<uint64_t, 4> timers{bits(m.escapeDelayMs), bits(m.blinkDelayMs), bits(m.escapeElapsedMs),
                                             bits(m.blinkElapsedMs)};
        require(timers == s.timers, w + ": timers +40..+64 differ");
        const std::array<int32_t, 6> tail{m.copCount, m.startEscape, m.escaping, m.blinking, m.locked,
                                          m.tutorialShown};
        require(std::equal(tail.begin(), tail.end(), s.tail.begin()), w + ": +72..+79 or s_bTutoWantedLevel differ");
        if (std::find(calls.begin(), calls.end(), std::array<int32_t, 3>{tutorialIds, 0x3080, 0x3081}) != calls.end())
            ++shownSteps;
        ++checks;
    }
    return shownSteps;
}

void wantedHostScripts(RetailWorldHud &hud, RetailAchievementState &achievementState) {
    size_t replayed = 0, skipped = 0;
    for (size_t si = 0; si < originalWantedScripts.size(); ++si) {
        const auto &steps = originalWantedScripts[si];
        if (!replayable(steps)) {
            ++skipped;
            continue;
        }
        replayScript(steps, "K32 script " + std::to_string(si), hud, achievementState);
        ++replayed;
    }
    std::cout << "K32 RetailWorldWantedHost: " << replayed << " original scripts replayed (" << skipped
              << " depend on the oracle's ScriptManager +78 = 0), " << checks << " steps\n";
    require(replayed >= 24 && replayed + skipped == originalWantedScripts.size(),
            "too few original scripts replayed through the K32 host");
}

// OG-241: the production-armed tutorial path (world_host_wanted_tutorial_original.inc). The original
// ran every script with ScriptManager +78 = 1 from the step after the ctor, so each one replays; its
// tutorial_production_armed rows equal the OG-219 review's derived trace (derive_tutorial.py). The
// original showed the tutorial on 1 + 6 + 3 steps: out of a cinematic only, through script set, the
// crime and assault ladders, raw + _processWantedLevel, a pursuit crime, restoreWantedLevel and a
// crime after a context clear; never while s_bTutoWantedLevel was set.
void wantedHostTutorialScripts(RetailWorldHud &hud, RetailAchievementState &achievementState) {
    const std::array<size_t, 3> expectedShown{1, 6, 3};
    require(originalWantedTutorialScripts.size() == expectedShown.size(), "OG-241 tutorial script count");
    size_t steps = 0, shown = 0;
    for (size_t si = 0; si < originalWantedTutorialScripts.size(); ++si) {
        const auto &script = originalWantedTutorialScripts[si];
        const auto name = "K32 armed tutorial script " + std::to_string(si);
        require(replayable(script) && script.size() > 1 && script[1].op == armed && script[1].a == 1,
                name + " is not armed from the ctor");
        size_t original = 0;
        for (const auto &s : script)
            for (const auto &c : s.calls)
                if (c[0] == tutorialIds) {
                    require(c[1] == 0x3080 && c[2] == 0x3081, name + ": original tutorial ids");
                    ++original;
                }
        require(original == expectedShown[si], name + ": the original's armed tutorial count differs");
        const auto native = replayScript(script, name, hud, achievementState);
        require(native == original, name + ": native tutorial count differs");
        steps += script.size();
        shown += native;
    }
    std::cout << "K32 RetailWorldWantedHost: " << originalWantedTutorialScripts.size()
              << " production-armed (+78 = 1) tutorial scripts replayed, " << steps << " steps, " << shown
              << " armed tutorials shown\n";
}

// The meter path the world load reaches first (OG-190's switchPlayerContext0 stop):
// PlayerTest::switchContext -> WantedLevelManager::resetWantedLevel 0x342f7d -> WantedMeter::resetTimer.
void meterResetSequence(RetailWorldHud &hud, RetailAchievementState &achievementState) {
    Session session;
    Calls calls;
    Tutorial tutorial;
    tutorial.calls = &calls;
    RetailWorldAchievements achievements{achievementState};
    RetailWorldWantedHost host{RetailWorldWantedOwners{session, hud, achievements, tutorial, {}}};
    hud.hud().wanted.timer = 1;
    hud.hud().wanted.wantedLevel = 3;
    host.meterResetTimer();
    require(hud.hud().wanted.timer == 0 && hud.hud().wanted.wantedLevel == 3, "meterResetTimer is +80 = 0 only");
    host.meterSetWantedLevel(6);
    require(hud.hud().wanted.wantedLevel == 3, "WantedMeter::setWantedLevel stores only values <= 5");
    host.meterSetWantedLevel(5);
    host.meterSetTimer(1);
    require(hud.hud().wanted.wantedLevel == 5 && hud.hud().wanted.timer == 1, "WantedMeter +76 / +80 stores");
    require(host.scriptTutorialsArmed(), "ScriptManager +78 is 1");
    // OG-254: the byte is the K29 owner's (Preferences::LoadAndApply block 3 stores 0 at 0x343c5c).
    session.tutorials = false;
    require(!host.scriptTutorialsArmed(), "ScriptManager +78 is read from the session's owner");
    session.tutorials = true;
    session.contextWord = 1;
    require(host.playerContextWord() == 1, "PlayerTest +428 is the session's context");
    bool threw = false;
    try {
        host.copCountMessage(4, 0);
    } catch (const std::logic_error &) {
        threw = true;
    }
    require(threw, "copCountMessage kind 4 has no original format");
    checks += 6;
}

// ---------------------------------------------------------------- DriveWell
// A stand-in for RetailVehicle with the accessors RetailDriveWellVehicleOf reads (the production
// instantiation over RetailVehicle is world_host_wanted.cpp's).
struct Car {
    struct Tuning {
        int32_t health = 1000;
    } tune;
    uint8_t flags = 0;
    int stores = 0;
    float kmh = 0.0f, skidAmount = 0.0f;
    std::array<bool, 4> contact{true, true, true, true};
    const Tuning &tuning() const { return tune; }
    std::uint8_t stopFlags() const { return flags; }
    void setStopFlags(std::uint8_t value) {
        flags = value;
        ++stores;
    }
    float getSpeedKmh() const { return kmh; }
    const std::array<bool, 4> &wheelContacts() const { return contact; }
    float skid() const { return skidAmount; }
};

void driveWell(RetailWantedState &wanted, RetailHud &hudManager) {
    Car car, other;
    std::vector<std::string> asked;
    RetailWorldDriveWellVehicles<Car> vehicles{[&](std::string_view name) -> Car * {
        asked.emplace_back(name);
        if (name == "aCar") return &car;
        if (name == "bCar") return &other;
        return nullptr;
    }};
    RetailTravelHooks hooks;
    hooks.driveWellVehicle = [&](std::string_view name) { return vehicles(name); };
    auto *adapter = hooks.driveWellVehicle("aCar");
    require(adapter && hooks.driveWellVehicle("aCar") == adapter && hooks.driveWellVehicle("bCar") != adapter &&
                !hooks.driveWellVehicle("player"),
            "one RetailDriveWellVehicleOf per Vehicle; null for a name without a Vehicle");
    require(asked.size() == 4, "every name is looked up");
    // MissionConditionDriveWell over the adapter: the ctor reads health and WantedLevelManager +8.
    std::vector<std::pair<int32_t, double>> log;
    RetailDriveWellSlot slot(*adapter, wanted, hudManager,
                             [&](int32_t kind, double value) { log.emplace_back(kind, value); });
    require(slot.fields().vehicleHealth == 1000 && slot.fields().wantedLevel == wanted.level() && slot.hud().shown,
            "MissionConditionDriveWell ctor 0x337151 over the Vehicle and WantedLevelManager +8");
    car.flags = 2 | 1;
    car.tune.health = 990;
    require(slot.evaluate(100), "evaluate passes");
    // evaluate 0x336e11: +511 &= ~2 (0x3370b4 bics / 0x3370b6 strb) and the run-over penalty print.
    require(car.flags == 1 && car.stores == 1, "evaluate stores Vehicle +511 & ~2 through setStopFlags");
    require(log.size() == 2 && log[0] == std::make_pair(0, 50.0) && log[1] == std::make_pair(1, 20.0),
            "evaluate's health and run-over penalties");
    require(slot.evaluate(100) && car.stores == 1, "bit 1 clear: no +511 store");
    slot.destroy();
    require(!slot.hud().shown, "~MissionConditionDriveWell hides the spy gauge");
    checks += 6;
}

// OG-472: the Vehicle a MissionConditionDriveWell holds outlives every despawn in the original
// (RetailDriveWellVehicleOf::freeze lists the addresses); the port frees its car. Every fixture is on the heap and
// every LiveCar read first checks the object is still alive (`this` only, no member read), so a read of a freed car
// fails here instead of passing by chance.
std::set<const void *> liveCars;
struct LiveCar {
    struct Tuning {
        int32_t health = 1000, maxHealth = 1000;
    } tune;
    uint8_t flags = 0;
    float kmh = 0.0f, skidAmount = 0.0f;
    std::array<bool, 4> contact{true, true, true, true};
    LiveCar() { liveCars.insert(this); }
    ~LiveCar() { liveCars.erase(this); }
    LiveCar(const LiveCar &) = delete;
    LiveCar &operator=(const LiveCar &) = delete;
    void touch() const {
        if (!liveCars.count(this)) throw std::runtime_error("OG-472: a DriveWell read of a destroyed Vehicle");
    }
    const Tuning &tuning() const { return touch(), tune; }
    std::uint8_t stopFlags() const { return touch(), flags; }
    void setStopFlags(std::uint8_t value) {
        touch();
        flags = value;
    }
    float getSpeedKmh() const { return touch(), kmh; }
    const std::array<bool, 4> &wheelContacts() const { return touch(), contact; }
    float skid() const { return touch(), skidAmount; }
};
// Owned by a std::shared_ptr like RetailVehicle (RetailLevelObject's enable_shared_from_this): tracked.
struct TrackedCar : LiveCar, std::enable_shared_from_this<TrackedCar> {};

void driveWellRelease(RetailWantedState &wanted, RetailHud &hudManager) {
    // A condition over a car the port releases, then destroys (playback.vehicle.reset()).
    auto car = std::make_unique<LiveCar>();
    auto vehicles = std::make_shared<RetailWorldDriveWellVehicles<LiveCar>>(
        [&](std::string_view name) -> LiveCar * { return name == "aCar" ? car.get() : nullptr; });
    RetailDriveWellVehicle *adapter = (*vehicles)("aCar");
    std::vector<std::pair<int32_t, double>> log;
    auto slot = std::make_unique<RetailDriveWellSlot>(*adapter, wanted, hudManager,
                                                      [&](int32_t kind, double value) { log.emplace_back(kind, value); });
    require(slot->evaluate(100) && log.empty(), "OG-472: evaluate over the live car");
    car->flags = 2 | 1;
    car->tune.health = 990;
    car->kmh = 12.5f;
    car->skidAmount = 0.25f;
    car->contact = {true, false, true, false};
    const auto observer = retailDriveWellReleaseObserver(std::weak_ptr(vehicles));
    observer(*car); // the vehicle world's ~CityVehiclePhysics call
    car.reset();
    require(vehicles->released() == 1 && !(*vehicles)("aCar"), "OG-472: release retires the car's adapter");
    require(adapter->health() == 990 && adapter->flags511() == 3 && adapter->speedKmh() == 12.5f &&
                adapter->skid() == 0.25f && adapter->wheelContacts() == std::array<bool, 4>{true, false, true, false},
            "OG-472: the released adapter keeps the Vehicle's last health, +511, speed, skid and wheel contacts");
    require(slot->evaluate(100), "OG-472: evaluate after the car was destroyed");
    require(adapter->flags511() == 1, "OG-472: evaluate's +511 & ~2 store goes to the kept state");
    require(log.size() == 2 && log[0] == std::make_pair(0, 50.0) && log[1] == std::make_pair(1, 20.0),
            "OG-472: the kept state's health and run-over penalties");
    require(slot->evaluate(100) && log.size() == 2, "OG-472: the cleared bit is not counted again");
    slot->destroy();
    slot.reset();

    // A despawn repairs the car first (Vehicle::disable 0x311018 / OnDespawn 0x310ea4 -> Vehicle::repair 0x30ba78).
    auto despawned = std::make_unique<LiveCar>();
    despawned->tune.health = 700;
    despawned->flags = 2;
    RetailDriveWellVehicle &repaired = vehicles->of(*despawned);
    vehicles->release(*despawned, true);
    despawned.reset();
    require(repaired.health() == 1000 && repaired.flags511() == 2, "OG-472: a despawn keeps +511 and repairs health");

    // A released adapter no longer follows the object, and the same object gets a fresh adapter.
    auto kept = std::make_unique<LiveCar>();
    RetailDriveWellVehicle &old = vehicles->of(*kept);
    vehicles->release(*kept, false);
    kept->flags = 4;
    require(old.flags511() == 0 && &vehicles->of(*kept) != &old && vehicles->of(*kept).flags511() == 4 &&
                vehicles->released() == 3,
            "OG-472: a released adapter is detached; the Vehicle gets a new one");
    vehicles->release(*kept, false);
    kept.reset();

    // No observer for a car destroyed after the adapters.
    auto late = std::make_unique<LiveCar>();
    vehicles->of(*late);
    vehicles.reset();
    observer(*late);

    // A tracked car destroyed without release: the next read throws instead of reading freed memory.
    auto tracked = std::make_shared<TrackedCar>();
    RetailWorldDriveWellVehicles<TrackedCar> trackedVehicles;
    RetailDriveWellVehicle &trackedAdapter = trackedVehicles.of(*tracked);
    require(trackedAdapter.health() == 1000, "OG-472: the tracked adapter reads the live car");
    tracked.reset();
    bool threw = false;
    try {
        trackedAdapter.health();
    } catch (const std::logic_error &) {
        threw = true;
    }
    require(threw, "OG-472: a read of a tracked Vehicle destroyed without release throws");

    // OG-472 review: a new tracked Vehicle at a destroyed, unreleased one's address gets a fresh adapter (the
    // session path's of()); the dead adapter stays alive and still throws.
    alignas(TrackedCar) unsigned char storage[sizeof(TrackedCar)];
    const auto inStorage = [&] {
        return std::shared_ptr<TrackedCar>(new (storage) TrackedCar, [](TrackedCar *p) { p->~TrackedCar(); });
    };
    auto first = inStorage();
    RetailDriveWellVehicle &dead = trackedVehicles.of(*first);
    first.reset();
    auto second = inStorage();
    second->tune.health = 640;
    RetailDriveWellVehicle &fresh = trackedVehicles.of(*second);
    threw = false;
    try {
        dead.health();
    } catch (const std::logic_error &) {
        threw = true;
    }
    require(&fresh != &dead && fresh.health() == 640 && threw,
            "OG-472: a Vehicle at a destroyed, unreleased Vehicle's address gets a fresh adapter");
    second.reset();
    checks += 10;
}

RetailSprite loadSprite(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    try {
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (assets.empty()) throw std::runtime_error("usage: world_host_wanted_test --assets <retail data>");
        ResourceFileSystem files(assets);
        const auto sprite = loadSprite(files);
        RetailHud retailHud(sprite);
        bool cutscene = false;
        NoPlayer player;
        NoControls controls;
        RetailWorldHud hud(retailHud, cutscene, player, controls);
        RetailAchievementState achievementState{readRetailAchievements(files)};
        wantedHostScripts(hud, achievementState);
        wantedHostTutorialScripts(hud, achievementState);
        meterResetSequence(hud, achievementState);
        {
            Session session;
            Calls calls;
            Tutorial tutorial;
            tutorial.calls = &calls;
            RetailWorldAchievements achievements{achievementState};
            RetailWorldWantedHost host{RetailWorldWantedOwners{session, hud, achievements, tutorial, {}}};
            RetailWantedState wanted;
            wanted.bindHost(&host);
            wanted.manager().tutorialShown = true;
            wanted.setLevel(2);
            driveWell(wanted, retailHud);
            driveWellRelease(wanted, retailHud);
        }
        std::cout << "K32 wanted / DriveWell host checks passed (" << checks << ").\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
