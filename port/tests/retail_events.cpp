// OG-115 EventManager tests. Every expected trace and state below was produced
// by executing the original ARM EventManager functions (0x00354664-0x00354a80)
// from the retail libsanangeles.so under unicorn with recording receivers and
// events (og115_events_oracle.py, see SCRIPT_VM.md "EventManager").
#include "retail_events.h"
#include "filesystem.h"
#include "retail_mission.h"
#include "retail_script_vm.h"
#include "retail_player_test_words.h"

#include <functional>
#include <new>
#include <optional>
#include <utility>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

std::vector<std::string> trace;
std::map<const RetailEventReceiver*, std::string> names;

class TraceEvent final : public RetailEvent {
public:
    TraceEvent(std::string name, int32_t id, bool* deleted = nullptr)
        : RetailEvent(id), name(std::move(name)), deleted(deleted) {}
    ~TraceEvent() override
    {
        if (deleted) *deleted = true;
    }
    int32_t eventId() const override
    {
        trace.push_back("getEventID " + name);
        return id;
    }
    std::string name;
    bool* deleted;
};

class TraceReceiver final : public RetailEventReceiver {
public:
    explicit TraceReceiver(std::string name) : name(std::move(name)) { names[this] = this->name; }
    void onEvent(const RetailEvent& event, RetailEventManager& manager) override
    {
        trace.push_back("onEvent " + name + " " + static_cast<const TraceEvent&>(event).name + " " +
                        std::to_string(manager.dispatchDepth()));
        if (during) during(manager);
    }
    std::string name;
    std::function<void(RetailEventManager&)> during;
};

std::string state(const RetailEventManager& m)
{
    std::ostringstream out;
    out << "depth " << m.dispatchDepth() << " groups";
    for (int32_t g = 0; g < m.groupCount(); ++g) {
        out << " " << m.groupEventId(g) << ":";
        for (const auto* r : m.receivers(g)) out << names.at(r);
    }
    out << " attach " << m.pendingAttachCount() << " detach " << m.pendingDetachCount() << " queued "
        << m.queuedCount();
    return out.str();
}

std::string take()
{
    std::string joined;
    for (const auto& line : trace) joined += (joined.empty() ? "" : "|") + line;
    trace.clear();
    return joined;
}

void testOracleSequence()
{
    auto m = std::make_unique<RetailEventManager>();
    TraceReceiver a("a"), b("b"), c("c"), d("d"), x("x");
    const TraceEvent e5("e5", 5), e7("e7", 7), e3("e3", 3);

    // oracle attachNow: returns [1,1,1,0,0,1]; groups 5:ab 7:c 9:d.
    const std::vector<bool> attached{m->attachNow(5, &a), m->attachNow(5, &b), m->attachNow(7, &c),
                                     m->attachNow(5, &a), m->attachNow(7, &c), m->attachNow(9, &d)};
    require(attached == std::vector<bool>{true, true, true, false, false, true}, "_attach return values");
    require(state(*m) == "depth 0 groups 5:ab 7:c 9:d attach 0 detach 0 queued 0", "_attach groups: " + state(*m));

    // oracle raise7/raise5/raise3: getEventID is read once per group visited; only the first match dispatches.
    m->raise(e7);
    require(take() == "getEventID e7|getEventID e7|onEvent c e7 1", "raise 7 order");
    m->raise(e5);
    require(take() == "getEventID e5|onEvent a e5 1|onEvent b e5 1", "raise 5 order");
    m->raise(e3);
    require(take() == "getEventID e3|getEventID e3|getEventID e3", "raise without listeners");

    // oracle detachNow: returns [1,0,0,1]; removing 7's only receiver shifts group 9 down.
    const std::vector<bool> detached{m->detachNow(5, &a), m->detachNow(5, &a), m->detachNow(8, &a),
                                     m->detachNow(7, &c)};
    require(detached == std::vector<bool>{true, false, false, true}, "_detach return values");
    require(state(*m) == "depth 0 groups 5:b 9:d attach 0 detach 0 queued 0", "_detach groups: " + state(*m));

    // oracle refresh: all pending detaches run before all pending attaches.
    require(m->attach(5, &x) && m->detach(5, &b) && m->attach(5, &b) && m->detach(9, &d), "attach/detach return true");
    require(state(*m) == "depth 0 groups 5:b 9:d attach 2 detach 2 queued 0", "pending queues: " + state(*m));
    m->refresh();
    require(state(*m) == "depth 0 groups 5:xb attach 0 detach 0 queued 0", "refresh order: " + state(*m));

    // oracle dispatchDeferred/afterDeferred: changes queued during onEvent wait for the next raise.
    x.during = [&](RetailEventManager& manager) {
        manager.attach(5, &c);
        manager.detach(5, &b);
    };
    m->raise(e5);
    require(take() == "getEventID e5|onEvent x e5 1|onEvent b e5 1", "deferred dispatch order");
    require(state(*m) == "depth 0 groups 5:xb attach 1 detach 1 queued 0", "deferred state: " + state(*m));
    x.during = {};
    m->raise(e5);
    require(take() == "getEventID e5|onEvent x e5 1|onEvent c e5 1", "deferred changes applied by raise");
    require(state(*m) == "depth 0 groups 5:xc attach 0 detach 0 queued 0", "after deferred: " + state(*m));

    // oracle refreshBlocked (refresh with dispatchDepth 1 changes nothing); the nested-raise
    // trace follows from it and the oracle raise traces.
    TraceReceiver nested("n");
    const TraceEvent e11("e11", 11);
    x.during = [&](RetailEventManager& manager) {
        manager.attach(11, &a);
        manager.refresh();
        trace.push_back("nested " + state(manager));
        manager.raise(e11);
    };
    m->raise(e5);
    require(take() == "getEventID e5|onEvent x e5 1|nested depth 1 groups 5:xc attach 1 detach 0 queued 0|"
                      "getEventID e11|onEvent c e5 1",
            "refresh must not apply pending changes while dispatching");
    x.during = {};

    // oracle updateEmpty/async/update: update is a no-op with an empty queue; with one queued
    // event it raises (refreshing the pending attach), deletes it, and never dequeues.
    m->update(16);
    require(state(*m) == "depth 0 groups 5:xc attach 1 detach 0 queued 0", "empty update: " + state(*m));
    bool deleted = false;
    m->raiseAsync(std::make_unique<TraceEvent>("e9", 9, &deleted));
    require(state(*m) == "depth 0 groups 5:xc attach 1 detach 0 queued 1", "raiseAsync: " + state(*m));
    bool threw = false;
    try {
        m->update(16);
    } catch (const RetailEventError&) {
        threw = true;
    }
    require(threw && deleted && take() == "getEventID e9|getEventID e9",
            "update must raise and delete queued[0] once, then report the retail non-terminating loop");
    require(state(*m) == "depth 0 groups 5:xc 11:a attach 0 detach 0 queued 1", "update state: " + state(*m));
}

// OG-676: a receiver that throws. The original has no exceptions, so the expected states are the ones its raise leaves
// after a complete dispatch: +4 back where it was (0x3549c6), the deferred changes still queued for the next refresh.
void testThrowingReceiver()
{
    auto m = std::make_unique<RetailEventManager>();
    TraceReceiver a("a"), b("b"), c("c"), d("d");
    const TraceEvent e5("e5", 5), e7("e7", 7);
    m->attachNow(5, &a);
    m->attachNow(5, &b);
    m->attachNow(7, &c);
    const std::runtime_error original("the receiver's own error");
    const auto raised = [&](const TraceEvent& event) -> std::string {
        try {
            m->raise(event);
        } catch (const std::runtime_error& error) {
            require(typeid(error) == typeid(std::runtime_error), "the receiver's exception keeps its type");
            return error.what();
        }
        return "no exception";
    };

    // The first receiver queues changes and throws: the second is not called and the depth is lowered.
    a.during = [&](RetailEventManager& manager) {
        manager.detach(5, &b);
        manager.attach(5, &d);
        throw original;
    };
    require(raised(e5) == original.what() && take() == "getEventID e5|onEvent a e5 1",
            "the receiver's error leaves raise unchanged");
    require(state(*m) == "depth 0 groups 5:ab 7:c attach 1 detach 1 queued 0", "after the error: " + state(*m));
    m->refresh(); // ApplicationWorld::quit and AIManager::clean's detaches depend on this one
    require(state(*m) == "depth 0 groups 5:ad 7:c attach 0 detach 0 queued 0", "refresh after the error: " + state(*m));

    // Nested: the inner raise throws through the outer one.
    a.during = [&](RetailEventManager& manager) { manager.raise(e7); };
    c.during = [&](RetailEventManager&) { throw original; };
    require(raised(e5) == original.what() && m->dispatchDepth() == 0, "an error through two raises lowers both depths");
    take();

    // A receiver that handles the inner error itself is still inside its own dispatch: depth 1, nothing applied.
    a.during = [&](RetailEventManager& manager) {
        require(raised(e7) == original.what(), "the inner error reaches the outer receiver");
        manager.detach(5, &d);
        manager.refresh();
        trace.push_back("handled " + state(manager));
    };
    m->raise(e5);
    require(take() == "getEventID e5|onEvent a e5 1|getEventID e7|getEventID e7|onEvent c e7 2|"
                      "handled depth 1 groups 5:ad 7:c attach 0 detach 1 queued 0|onEvent d e5 1",
            "a handled inner error leaves the outer dispatch as it was");
    require(m->dispatchDepth() == 0, "the outer raise ends at depth 0");
}

// A receiver created and destroyed between two refreshes (an AI controller of an NPC that despawns before the next
// raise). The oracle's order, detaches then attaches, would leave its freed pointer in the group.
void testDestroyedPendingReceiver()
{
    struct Controller final : RetailEventReceiver {
        RetailEventManager& events;
        int& calls;
        Controller(RetailEventManager& m, int& c) : events(m), calls(c)
        {
            events.attach(5, this);
            events.attach(9, this);
        }
        ~Controller() override
        {
            events.detach(5, this);
            events.detach(9, this);
        }
        void onEvent(const RetailEvent&, RetailEventManager&) override { ++calls; }
    };
    auto m = std::make_unique<RetailEventManager>();
    TraceReceiver a("a"), b("b");
    int calls = 0;
    m->attachNow(5, &a);
    alignas(Controller) unsigned char storage[sizeof(Controller)];
    auto* gone = new (storage) Controller(*m, calls);
    m->attach(5, &b);
    gone->~Controller();
    require(m->pendingAttachCount() == 3 && m->pendingDetachCount() == 2, "the queues keep the destroyed receiver");
    m->refresh();
    require(state(*m) == "depth 0 groups 5:ab attach 0 detach 0 queued 0", "destroyed receiver: " + state(*m));

    // The next controller in the same memory is another receiver: only its own attaches count.
    new (storage) Controller(*m, calls);
    reinterpret_cast<Controller*>(storage)->~Controller();
    auto* reused = new (storage) Controller(*m, calls);
    m->raise(TraceEvent("e9", 9));
    require(calls == 1 && m->groupCount() == 2 && m->receivers(1).size() == 1, "a receiver in reused memory is attached once");
    reused->~Controller();
    m->refresh();
    require(state(*m) == "depth 0 groups 5:ab attach 0 detach 0 queued 0", "the reused memory's receiver leaves");

    // Destroyed inside a dispatch: the queues wait for the next raise, which must not reach it.
    take();
    a.during = [&](RetailEventManager& manager) { Controller(manager, calls); };
    m->raise(TraceEvent("e5", 5));
    a.during = {};
    m->raise(TraceEvent("e5", 5));
    require(calls == 1 && take() == "getEventID e5|onEvent a e5 1|onEvent b e5 1|getEventID e5|onEvent a e5 1|onEvent b e5 1",
            "a receiver destroyed during a dispatch is not called");

    // A living receiver keeps the original's result: attach, then detach, ends attached.
    TraceReceiver living("l");
    m->attach(7, &living);
    m->detach(7, &living);
    m->refresh();
    require(state(*m) == "depth 0 groups 5:ab 7:l attach 0 detach 0 queued 0", "living receiver: " + state(*m));
}

void testCapacity()
{
    auto m = std::make_unique<RetailEventManager>();
    std::vector<std::unique_ptr<TraceReceiver>> receivers;
    for (int i = 0; i < RetailEventManager::capacity; ++i) {
        receivers.push_back(std::make_unique<TraceReceiver>("r"));
        require(m->attachNow(1, receivers.back().get()), "group fills to capacity");
    }
    TraceReceiver extra("e");
    bool threw = false;
    try {
        m->attachNow(1, &extra);
    } catch (const RetailEventError&) {
        threw = true;
    }
    require(threw, "a 201st receiver must not alias ListenerGroup::count");
    threw = false;
    try {
        m->detachNow(1, receivers.front().get());
    } catch (const RetailEventError&) {
        threw = true;
    }
    require(threw, "detaching from a full group must not alias ListenerGroup::count");
    auto pending = std::make_unique<RetailEventManager>();
    for (int i = 0; i < RetailEventManager::capacity; ++i) pending->attach(i, &extra);
    threw = false;
    try {
        pending->attach(0, &extra);
    } catch (const RetailEventError&) {
        threw = true;
    }
    require(threw, "a 201st pending attach must not alias pendingAttachCount");
}
// ---- RetailScriptExecution delegation to RetailScriptVm (OG-115) ----

std::vector<uint8_t> word(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

std::vector<uint8_t> text(const std::string& value)
{
    auto bytes = word(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

const auto ignore = [](const CityScriptCommand&, int32_t) -> bool {
    throw std::runtime_error("RetailScriptExecution called the retired dispatch fallback.");
};

void testWaitTiming()
{
    // OG-114 oracle: Wait(400) at 100 ms ticks completes on the 6th call (the first call only
    // loads the counter). The retired native interpreter completed it on the 5th.
    RetailScriptExecution scripts({{{57, word(400)}}});
    scripts.unlock(0, -1, 0);
    int saves = 0, refreshes = 0;
    for (int call = 1; call <= 6; ++call) {
        require(scripts.state(0) == RetailScriptState::active, "Wait finished before call " + std::to_string(call));
        scripts.execute(0, 100, 0, ignore, [&] { ++refreshes; }, [&] { ++saves; });
        require(scripts.vm().counter(0) == (call < 6 ? 400 - 100 * (call - 1) : -1), "Wait counter");
    }
    require(scripts.state(0) == RetailScriptState::locked && saves == 1 && refreshes == 1,
            "Wait(400) did not finish on the 6th 100 ms call");
    // Wait(0) completes on the 2nd call.
    RetailScriptExecution zero({{{57, word(0)}}});
    zero.unlock(0, -1, 0);
    zero.execute(0, 16, 0, ignore, [] {}, [] {});
    require(zero.state(0) == RetailScriptState::active, "Wait(0) finished on its first call");
    zero.execute(0, 16, 0, ignore, [] {}, [] {});
    require(zero.state(0) == RetailScriptState::locked, "Wait(0) did not finish on its second call");
}

std::string unboundMessage(const std::function<void()>& body)
{
    try {
        body();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

void testUnboundHost()
{
    // WaitCheckpoint needs LevelObject::s_type, positions and checkpoint data that no native hook backs.
    RetailScriptExecution checkpoint({{{64, text("Checkpoint_A")}}});
    checkpoint.unlock(0, -1, 0);
    RetailTravelHooks travel;
    std::vector<std::string> activated;
    travel.setActive = [&](std::string_view name, bool active) { activated.push_back(std::string(name) + (active ? "+" : "-")); };
    const auto message = unboundMessage([&] {
        checkpoint.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel);
    });
    require(message == "unbound host: LevelObject::s_type (objectCategory) [script 0 opcode 64 record 0]",
            "WaitCheckpoint did not report its unbound host: " + message);
    require(activated == std::vector<std::string>{"Checkpoint_A+"}, "checkpoint enable did not reach setActive");
    // A host method with no backend at all (WaitShot: LevelObject::isPhotographed).
    RetailScriptExecution shot({{{88, text("Target")}}});
    shot.unlock(0, -1, 0);
    require(unboundMessage([&] { shot.execute(0, 16, 0, ignore, [] {}, [] {}); }) ==
                "unbound host: LevelObject::isPhotographed 0x002f1441 [script 0 opcode 88 record 0]",
            "WaitShot did not report LevelObject::isPhotographed");
    // Commands whose native hook is missing do not fall back or succeed silently.
    RetailScriptExecution objective({{{66, word(16398)}}});
    objective.unlock(0, -1, 0);
    require(unboundMessage([&] { objective.execute(0, 16, 0, ignore, [] {}, [] {}); }).rfind(
                "unbound host: Mission::objective 0x003363bd", 0) == 0,
            "MissionObjective without the Mission text state was not reported");
}

void testCheckpointCompletion()
{
    // WaitCheckpoint (64) end to end: activation, completion inside the radius, the tail's
    // Mission::message(-1) and PlayerTest +312/+368/+372 stores, and the script's end.
    RetailScriptObjectIndex objects;
    objects.category.fill(-1);
    objects.category[0] = 6;
    RetailScriptObjectRecord gate;
    gate.tag = 6;
    gate.metatype = 0;
    gate.position = {100, 200, 0};
    gate.checkpoint = RetailScriptCheckpointFields{150, -1, -1, true};
    objects.objects.emplace("Gate", gate);
    RetailMissionTextState missionText;
    missionText.currentMessage = 0x4010; // an objective still in the box
    missionText.lastObjectiveText = 0x4010;
    RetailPlayerScriptState player;
    player.nearVehicle = testWord("aLincoln_00");
    player.moveToTarget = testWord("aLincoln_00");
    std::array<float, 3> position{1000, 200, 0};
    std::vector<std::string> log;
    RetailTravelHooks travel;
    travel.objects = &objects;
    travel.missionText = &missionText;
    travel.player = &player;
    travel.occupiedVehicle = [] { return std::string_view{}; };
    travel.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "Player") return position;
        return std::nullopt;
    };
    travel.playerCarState = [] { return std::optional<int32_t>(0); };
    travel.setActive = [&](std::string_view name, bool active) { log.push_back(std::string(name) + (active ? "+" : "-")); };
    travel.stopObject = [&](std::string_view name) { log.push_back("stop " + std::string(name)); };
    RetailMissionHooks mission;
    mission.wantedLevel = [] { return 0; };
    const std::function<void(const CityAudioCue&)> audio = [&](const CityAudioCue& cue) {
        log.push_back("sound " + std::to_string(cue.soundId));
    };
    RetailScriptExecution scripts({{{64, text("Gate")}}});
    scripts.unlock(0, -1, 0);
    int saves = 0;
    const auto tick = [&] { scripts.execute(0, 16, 0, ignore, [] {}, [&] { ++saves; }, false, &travel, audio, &mission); };
    tick();
    require(log == std::vector<std::string>{"Gate+"} && scripts.state(0) == RetailScriptState::active,
            "checkpoint did not activate and wait outside its radius");
    position = {150, 250, 0};
    tick();
    require(log == std::vector<std::string>{"Gate+", "stop Player", "Gate-"} && saves == 1 &&
                scripts.state(0) == RetailScriptState::locked,
            "checkpoint completion did not stop the player, release the marker and finish");
    require(missionText.currentMessage == -1 && missionText.unknown8 == 0 && missionText.unknown12 == 0 && missionText.hud.textId == -1 &&
                missionText.hud.durationMs == 0 && missionText.hud.slot == 9 && missionText.hudRequests == 1 &&
                missionText.lastObjectiveText == 0x4010 && !player.nearVehicle && !player.moveToTarget,
            "Mission::message(-1) or the PlayerTest +312/+368 stores differ");
    // Mission::message(id) shows the box for 3 s and plays sound 224 only when the id changes.
    RetailScriptExecution objective({{{66, word(0x4011)}, {66, word(0x4011)}}});
    mission.showObjective = [&](uint32_t id) { log.push_back("objective " + std::to_string(id)); };
    objective.unlock(0, -1, 0);
    log.clear();
    objective.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, audio, &mission);
    require(log == std::vector<std::string>{"objective 16401", "sound 224", "objective 16401"} &&
                missionText.currentMessage == 0x4011 && missionText.lastObjectiveText == 0x4011 && missionText.hud.textId == 0x4011 &&
                missionText.hud.durationMs == 3000 && missionText.unknown8 == 3000 && missionText.hudRequests == 3,
            "Mission::objective/message state or sound 224 differ");
}

void testStopObjectAndCarCheckpoint()
{
    // OG-174: StopObject (99, 0x33a280) is findObject + LevelObject::Stop (vtable +0x70); it never
    // exits a vehicle (ActorGetOut is opcode 39, 0x33af0c). Bound, it reaches travel.stopObject;
    // unbound, it reports LevelObject::Stop.
    std::vector<std::string> log;
    RetailTravelHooks stopping;
    stopping.stopObject = [&](std::string_view name) { log.push_back("stop " + std::string(name)); };
    RetailScriptExecution stop({{{99, text("aVan_00")}}});
    stop.unlock(0, -1, 0);
    stop.execute(0, 16, 0, ignore, [] {}, [] {}, false, &stopping);
    require(log == std::vector<std::string>{"stop aVan_00"} && stop.state(0) == RetailScriptState::locked,
            "StopObject did not stop the van through travel.stopObject");
    RetailTravelHooks none;
    RetailMissionHooks mission;
    RetailScriptExecution unboundStop({{{99, text("aVan_00")}}});
    unboundStop.unlock(0, -1, 0);
    require(unboundMessage([&] { unboundStop.execute(0, 16, 0, ignore, [] {}, [] {}, false, &none, {}, &mission); }) ==
                "unbound host: LevelObject::Stop 0x00316839 [script 0 opcode 99 record 0]",
            "StopObject without travel.stopObject did not report LevelObject::Stop");

    // WaitCheckpointCar (105, metatype 23) with the player out of the required car: the checkpoint
    // is disabled and the car highlighted (showHighlight 1 -> trackVehicle). Seated, the command
    // tests isEnabled of the checkpoint it disabled, answered by travel.checkpointEnabled from the
    // state setActive writes (false), enables it again and completes.
    RetailScriptObjectIndex objects;
    objects.category.fill(-1);
    objects.category[23] = 6;
    RetailScriptObjectRecord gate;
    gate.tag = 6;
    gate.metatype = 23;
    gate.position = {100, 200, 0};
    gate.checkpoint = RetailScriptCheckpointFields{150, -1, -1, true};
    objects.objects.emplace("Gate", gate);
    RetailMissionTextState missionText;
    RetailPlayerScriptState player;
    bool seated = false;
    std::array<float, 3> position{120, 210, 0};
    RetailTravelHooks travel;
    travel.objects = &objects;
    travel.missionText = &missionText;
    travel.player = &player;
    travel.occupiedVehicle = [&] { return seated ? std::string_view("aVan_00") : std::string_view{}; };
    travel.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
        if (name == "Player" || name == "aVan_00") return position;
        return std::nullopt;
    };
    travel.playerCarState = [] { return std::optional<int32_t>(0); };
    bool gateEnabled = false;
    travel.setActive = [&](std::string_view name, bool active) {
        if (name == "Gate") gateEnabled = active;
        log.push_back(std::string(name) + (active ? "+" : "-"));
    };
    travel.trackVehicle = [&](std::string_view name, bool tracked) {
        log.push_back("track " + std::string(name) + (tracked ? " on" : " off"));
    };
    travel.stopObject = [&](std::string_view name) { log.push_back("stop " + std::string(name)); };
    mission.wantedLevel = [] { return 0; };
    const std::function<void(const CityAudioCue&)> audio = [&](const CityAudioCue& cue) {
        log.push_back("sound " + std::to_string(cue.soundId));
    };
    auto payload = text("Gate");
    const auto car = text("aVan_00");
    payload.insert(payload.end(), car.begin(), car.end());
    RetailScriptExecution drive({{{105, payload}}});
    drive.unlock(0, -1, 0);
    const auto tick = [&] { drive.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, audio, &mission); };
    log.clear();
    tick();
    require(log == std::vector<std::string>{"Gate+", "track aVan_00 on", "Gate-", "sound 224"} &&
                drive.state(0) == RetailScriptState::active && missionText.currentMessage == 0x3023,
            "WaitCheckpointCar on foot did not hide the checkpoint, highlight the van and show 0x3023");
    seated = true;
    // Without the query, isEnabled of the disabled checkpoint stays an explicit unbound error.
    RetailScriptExecution unknown({{{105, payload}}});
    unknown.unlock(0, -1, 0);
    seated = false;
    unknown.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, audio, &mission);
    seated = true;
    require(unboundMessage([&] { unknown.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, audio, &mission); }) ==
                "unbound host: LevelObject::isEnabled 0x0031683d [script 0 opcode 105 record 0]",
            "isEnabled of a checkpoint without travel.checkpointEnabled was not reported");
    travel.checkpointEnabled = [&](std::string_view name) -> std::optional<bool> {
        if (name != "Gate") return std::nullopt;
        return gateEnabled;
    };
    log.clear();
    tick();
    require(log == std::vector<std::string>{"track aVan_00 off", "Gate+", "stop Player", "Gate-"} &&
                drive.state(0) == RetailScriptState::locked,
            "WaitCheckpointCar did not re-enable its released checkpoint and complete in the van");
}

// OG-500: WaitCheckpointCar (105) through bindRetailCheckpointMarker, the one binding every CityRender drive site uses.
// On a metatype 23 checkpoint the player leaving the car disables it (the marker resets) and every later frame on foot
// tests LevelObject::isEnabled 0x31683d, answered false from the marker (no unbound stop); seated again outside the
// radius the checkpoint is enabled again (the marker is set from the clock); inside it completes. On a plain checkpoint
// (scripts 19 / 20: metatype 18) case 105 is case 64: no car test, no disable and no isEnabled while on foot.
void testCheckpointMarkerBinding()
{
    for (const int32_t metatype : {23, 18}) {
        RetailScriptObjectIndex objects;
        objects.category.fill(-1);
        objects.category[metatype] = 6;
        RetailScriptObjectRecord gate;
        gate.tag = 6;
        gate.metatype = metatype;
        gate.position = {100, 200, 0};
        gate.checkpoint = RetailScriptCheckpointFields{150, -1, -1, true};
        objects.objects.emplace("Gate", gate);
        RetailMissionTextState missionText;
        RetailPlayerScriptState player;
        bool seated = true;
        std::array<float, 3> position{1000, 2000, 0};
        RetailTravelHooks travel;
        travel.objects = &objects;
        travel.missionText = &missionText;
        travel.player = &player;
        travel.occupiedVehicle = [&] { return seated ? std::string_view("aLincoln_00") : std::string_view{}; };
        travel.objectPosition = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
            if (name == "Player" || name == "aLincoln_00") return position;
            return std::nullopt;
        };
        travel.playerCarState = [] { return std::optional<int32_t>(0); };
        std::vector<std::string> log;
        travel.trackVehicle = [&](std::string_view name, bool tracked) {
            log.push_back("track " + std::string(name) + (tracked ? " on" : " off"));
        };
        travel.stopObject = [&](std::string_view name) { log.push_back("stop " + std::string(name)); };
        std::optional<double> marker;
        double clock = 100;
        bindRetailCheckpointMarker(travel, "Gate", marker, [&] { return clock; }, nullptr);
        int queries = 0;
        const auto bound = travel.checkpointEnabled;
        travel.checkpointEnabled = [&](std::string_view name) {
            ++queries;
            return bound(name);
        };
        RetailMissionHooks mission;
        mission.wantedLevel = [] { return 0; };
        mission.showObjective = [&](uint32_t id) { log.push_back("objective " + std::to_string(id)); };
        const std::function<void(const CityAudioCue&)> audio = [&](const CityAudioCue&) {};
        auto payload = text("Gate");
        const auto car = text("aLincoln_00");
        payload.insert(payload.end(), car.begin(), car.end());
        RetailScriptExecution drive({{{105, payload}}});
        drive.unlock(0, -1, 0);
        const auto tick = [&] { drive.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, audio, &mission); };
        tick(); // seated, outside the radius: enabled, waiting
        require(marker == std::optional<double>(100) && drive.state(0) == RetailScriptState::active,
                "WaitCheckpointCar seated did not enable its checkpoint through the marker binding");
        seated = false;
        clock = 200;
        const int before = queries;
        for (int frame = 0; frame < 4; ++frame) tick();
        if (metatype == 23) {
            require(!marker && drive.state(0) == RetailScriptState::active && queries - before == 4,
                    "WaitCheckpointCar on foot did not disable its checkpoint and answer isEnabled from the marker");
        } else {
            require(marker == std::optional<double>(100) && drive.state(0) == RetailScriptState::active &&
                        queries == before,
                    "WaitCheckpointCar on a plain checkpoint tested the car or disabled it on foot");
        }
        seated = true;
        clock = 300;
        tick();
        require(marker == std::optional<double>(metatype == 23 ? 300 : 100) && drive.state(0) == RetailScriptState::active,
                "WaitCheckpointCar seated again did not enable its checkpoint again");
        position = {120, 210, 0};
        tick();
        require(!marker && drive.state(0) == RetailScriptState::locked && !log.empty() && log.back() == "stop Player",
                "WaitCheckpointCar did not complete at its checkpoint in the car");
        // Another object's setActive: ignored with nullptr, a logic error with a `missing` text; the query answers
        // only for its own checkpoint.
        travel.setActive("Other", true);
        require(!marker && !bound("Other"), "The checkpoint marker binding answered for another object");
        bindRetailCheckpointMarker(travel, "Gate", marker, [&] { return clock; }, "Missing test checkpoint.");
        bool threw = false;
        try {
            travel.setActive("Other", true);
        } catch (const std::logic_error&) {
            threw = true;
        }
        require(threw && !marker, "The checkpoint marker binding did not reject another object");
    }
}

void testFusedCommands()
{
    // SetAnim2, ActorWalkTo, ActorWalkPath (34) and ActorRunPath (35) each reach their native hook once.
    const auto names = [](const std::string& a, const std::string& b) {
        auto bytes = text(a);
        const auto second = text(b);
        bytes.insert(bytes.end(), second.begin(), second.end());
        return bytes;
    };
    auto anim = text("cut_talk");
    const auto loop = text("move_idle"), actor = text("Juan_00");
    anim.insert(anim.end(), loop.begin(), loop.end());
    anim.insert(anim.end(), actor.begin(), actor.end());
    RetailScriptExecution scripts({{{7, anim}, {25, names("Juan_00", "Marker_A")}, {34, names("Juan_00", "Path_A")},
                                    {35, names("Juan_00", "Path_B")}}});
    scripts.unlock(0, -1, 0);
    RetailMissionHooks mission;
    std::vector<std::string> calls;
    mission.animateActor = [&](const CityScriptActorAnimation& a) { calls.push_back("anim " + a.actor + " " + a.first + " " + *a.loop); };
    using Action = CityScriptActorMovement::Action;
    mission.actorMove = [&](const CityScriptActorMovement& m) {
        const char* kinds[] = {"walkTo", "runTo", "runPath", "walkPath"};
        calls.push_back(std::string(kinds[static_cast<int>(m.action)]) + " " + m.actor + " " + m.target);
    };
    int refreshes = 0;
    scripts.execute(0, 16, 0, ignore, [&] { ++refreshes; }, [] {}, false, nullptr, {}, &mission);
    require(calls == std::vector<std::string>{"anim Juan_00 cut_talk move_idle", "walkTo Juan_00 Marker_A",
                                              "walkPath Juan_00 Path_A", "runPath Juan_00 Path_B"} &&
                refreshes == 4 && scripts.state(0) == RetailScriptState::locked,
            "fused commands did not reach their hooks once, in order, with 34 = walk path and 35 = run path");
    (void)Action::walkTo;
}

struct StartupWorld {
    RetailCinematicPhase phase = RetailCinematicPhase::gameplay;
    std::vector<std::string> log;
    uint8_t opacity = 255;
    RetailMissionHooks hooks;
    RetailTravelHooks travel;
    std::function<void(const CityAudioCue&)> audio;
    StartupWorld()
    {
        hooks.cinematicPhase = [this] { return phase; };
        hooks.setCinematicPhase = [this](RetailCinematicPhase requested, bool skipping) {
            log.push_back("phase " + std::to_string(static_cast<int>(requested)) + (skipping ? " skip" : ""));
            phase = skipping && requested == RetailCinematicPhase::leavingStartup ? RetailCinematicPhase::gameplay : requested;
        };
        hooks.selectCamera = [this](const CityScriptCamera& camera) {
            log.push_back("camera " + camera.scene.value_or("follow") + " " + std::to_string(camera.transitionMs));
        };
        hooks.setFadeOpacity = [this](uint8_t alpha) { opacity = alpha; };
        hooks.selectCinematicAnimation = [this](int32_t animation) { log.push_back("bars " + std::to_string(animation)); };
        hooks.missionState = [] { return 0; };
        hooks.menuDepth = [] { return 0; };
        hooks.controlsLocked = [] { return true; };
        hooks.playerScriptedMovement = [] { return false; };
        travel.occupiedVehicle = [] { return std::string_view{}; };
        audio = [this](const CityAudioCue& cue) {
            log.push_back(std::string(cue.action == CityAudioAction::stop ? "stop " : "play ") + std::to_string(cue.soundId));
        };
    }
    // city_view CityStartupPlayback::advance: the ScriptManager::update state switch runs first.
    void advance(RetailScriptExecution& scripts, uint32_t script, bool skip = false)
    {
        if (phase == RetailCinematicPhase::enteringStartup) phase = RetailCinematicPhase::startup;
        if (phase == RetailCinematicPhase::leavingStartup) phase = RetailCinematicPhase::gameplay;
        scripts.execute(script, 16, 0, ignore, [] {}, [this] { log.push_back("save"); },
                        skip && phase == RetailCinematicPhase::startup, &travel, audio, &hooks);
    }
};

void testRetailObjectIndex(const char* root)
{
    // OG-115 script object index over the retail level records (Checkpoint::Read via the OG-116
    // GameObjectManager, s_type per LevelObject::Load, Checkpoint::Load field mapping).
    ResourceFileSystem files(root);
    const auto city = loadCityAssets(files);
    const auto index = buildRetailScriptObjectIndex(city, loadCityMetatypeCatalog(files));
    const auto category = [&](const char* name) {
        const auto* record = index.find(name);
        require(record && record->metatype >= 0, std::string("missing retail object ") + name);
        return index.category[record->metatype];
    };
    require(category("aLincoln_00") == 3 && category("Juan_00") == 5 && category("CheckpointWalk_c2m0") == 6 &&
                category("Marker_StoleCar_00") == 10,
            "retail s_type categories differ from the record types");
    const auto* walk = index.find("CheckpointWalk_c2m0");
    require(walk->checkpoint && walk->checkpoint->radius > 0, "opening checkpoint lost its radius");
    size_t checkpoints = 0, mismatched = 0;
    // Every name keeps its first record; a metatype whose records disagree on the type would make
    // s_type depend on load order. The retail data has none.
    std::map<int32_t, int32_t> typeOfMetatype;
    for (const auto& [name, record] : index.objects) {
        checkpoints += record.checkpoint.has_value();
        if (record.metatype < 0) continue;
        const auto [it, inserted] = typeOfMetatype.emplace(record.metatype, record.tag);
        mismatched += !inserted && it->second != record.tag;
    }
    require(checkpoints > 0 && mismatched == 0, "retail metatypes mix record types: " + std::to_string(mismatched));
    std::cout << "retail_events: " << index.objects.size() << " named level objects, " << checkpoints
              << " checkpoints indexed\n";
}

void testRetailOpening(const char* root)
{
    testRetailObjectIndex(root);
    ResourceFileSystem files(root);
    const auto program = loadCityScriptProgram(files);
    constexpr uint32_t startup = 94, mission = 17;
    {
        RetailScriptExecution scripts(program);
        StartupWorld world;
        scripts.reset(0, false, startup);
        int ticks = 0;
        bool sawVisible = false;
        while (scripts.state(startup) != RetailScriptState::locked && ticks < 2500) {
            world.advance(scripts, startup);
            sawVisible |= world.opacity == 0;
            ++ticks;
        }
        // 1 tick to enter state 4, FadeIn 2000 (126 ticks), Wait 2000/5000/7000 (126/313/438 ticks,
        // each one tick longer than the retired interpreter), FadeOut 2000, and the state-6 tick.
        require(ticks == 1132, "startup script 94 handed off after " + std::to_string(ticks) + " ticks, not 1132");
        const std::vector<std::string> expected{
            "phase 4", "camera SceneCamera_C2M0_08 0", "camera SceneCamera_C2M0_07 20000", "play 4", "bars 1",
            "bars -1", "stop 4", "phase 6", "save"};
        require(world.log == expected, "startup host trace differs");
        require(sawVisible && world.opacity == 255 && scripts.state(mission) == RetailScriptState::active,
                "startup fades or UnlockScript(17) differ");
        require(scripts.worldFields().missionSkipFade && !scripts.worldFields().touchScreenInputs,
                "startup FadeOut/CamSet fields differ");
        // beginMission: script 17 runs FadeOut(0) and blocks in MissionStart.
        RetailMissionHooks begin;
        std::optional<uint32_t> selected;
        int32_t duration = 0;
        uint8_t opacity = 77; // unchanged: the startup's FadeOut already left s_fadeIntensity at 255
        auto phase = world.phase;
        begin.cinematicPhase = [&] { return phase; };
        begin.controlsLocked = [] { return false; };
        begin.menuDepth = [] { return 0; };
        begin.missionState = [] { return 0; };
        begin.setFadeOpacity = [&](uint8_t alpha) { opacity = alpha; };
        begin.startMission = [&](uint32_t id, int32_t ms) { selected = id; duration = ms; };
        scripts.execute(mission, 0, 0, ignore, [] {}, [] {}, false, nullptr, {}, &begin);
        require(selected == 0u && duration == -1 && opacity == 77 && scripts.vm().commandIndex(mission) == 1 &&
                scripts.state(mission) == RetailScriptState::active,
                "script 17 did not select mission 0 and block in MissionStart");
    }
    {
        // Skip: the first advance enters state 4; the second runs ScriptManager::skipCutscene and
        // finishes the startup in the same tick, resuming blocking commands at state 6.
        RetailScriptExecution scripts(program);
        StartupWorld world;
        scripts.reset(0, false, startup);
        world.advance(scripts, startup, true);
        require(scripts.state(startup) == RetailScriptState::active, "skip finished before the cinematic began");
        world.log.clear();
        world.advance(scripts, startup, true);
        const std::vector<std::string> expected{
            "camera SceneCamera_C2M0_08 0", "camera SceneCamera_C2M0_07 0", "bars 1", "bars -1", "stop 4",
            "phase 6 skip", "phase 0", "save"};
        require(world.log == expected && scripts.state(startup) == RetailScriptState::locked &&
                    world.opacity == 255 && !scripts.vm().areBlockingCommandsSkipped() &&
                    !scripts.worldFields().cutsceneSkipped,
                "skipped startup trace differs");
    }
}

// ---- ScriptManager::update 0x0033f511 ----

class ManagerWorld final : public RetailScriptManagerHost {
public:
    std::vector<std::string> log;
    int32_t state = 0, mission = 0, nameAnimation = -1, bars = -1, intro = -1;
    bool barsOver = true, newAchievement = false, tutorials = false, weaponVisible = false;
    uint32_t flags = 0;
    int32_t vehicleNameAnimation() override { return nameAnimation; }
    bool vehicleNameAnimationOver() override { return false; }
    void updateVehicleNameAnimation(int32_t e) override { log.push_back("nameUpdate " + std::to_string(e)); }
    void setVehicleNameAnimation(int32_t a) override { nameAnimation = a; log.push_back("nameAnim " + std::to_string(a)); }
    void setText(int32_t slot, int32_t id) override { log.push_back("setText " + std::to_string(slot) + " " + std::to_string(id)); }
    int32_t textId(int32_t) override { return -1; }
    std::optional<int32_t> playerVehicleNameText() override { return {}; }
    int32_t cinematicState() override { return state; }
    void setInCutscene() override {}
    void updateSkipButton() override {}
    bool skipButtonTouched() override { return false; }
    void checkScreenPress() override { log.push_back("checkScreenPress"); }
    void setBarsAnimation(int32_t a) override { bars = a; log.push_back("bars " + std::to_string(a)); }
    int32_t barsAnimation() override { return bars; }
    bool barsAnimationOver() override { return barsOver; }
    void updateBars(int32_t) override { log.push_back("barsUpdate"); }
    void setManagerState(int32_t s) override { state = s; log.push_back("state " + std::to_string(s)); }
    uint32_t playerFlags() override { return flags; }
    bool playerUnknown424() override { return false; }
    int32_t missionState() override { return mission; }
    void enterFailure() override { log.push_back("failure"); }
    void missionUpdate(int32_t e) override { log.push_back("missionUpdate " + std::to_string(e)); }
    bool hasNewCompletedAchievements() override { return std::exchange(newAchievement, false); }
    void showNextAchievement() override { log.push_back("achievement"); }
    void hideAchievement() override { log.push_back("hideAchievement"); }
    bool tutorialsEnabled() override { return tutorials; }
    int32_t menuDepth() override { return 0; }
    bool hudMessageDisplayed() override { return false; }
    bool playerFlag383() override { return false; }
    bool hudWeaponVisible() override { return weaponVisible; }
    void showWeaponTutorial() override { log.push_back("weaponTutorial"); tutorials = false; }
    int32_t introAnimation() override { return intro; }
    bool introAnimationOver() override { return false; }
    void updateIntroAnimation(int32_t) override { log.push_back("intro"); }
    bool updateRevive(int32_t) override { return false; }
};

class CountingHost final : public RetailScriptHost {
    // Only the VM paths these manager tests reach are answered; anything else fails the test.
#define OG115_NO(...) __VA_ARGS__ override { throw std::runtime_error("unexpected VM host call " #__VA_ARGS__); }
public:
    int32_t context = 0;
    std::vector<std::string>* log = nullptr;
    RetailScriptObject player() override { return 1; }
    int32_t playerContext() override { return context; }
    int32_t raceState() override { return 0; }
    void refreshEvents() override {}
    void saveGame() override { log->push_back("saveGame"); }
    void missionIdle() override { log->push_back("missionIdle"); }
    OG115_NO(RetailScriptObject gameObjectByName(const std::string&, bool))
    OG115_NO(std::vector<RetailScriptObject> gameObjects())
    OG115_NO(int32_t objectCategory(RetailScriptObject))
    OG115_NO(std::optional<std::string> objectName(RetailScriptObject))
    OG115_NO(bool isEnabled(RetailScriptObject))
    OG115_NO(void enable(RetailScriptObject))
    OG115_NO(void disable(RetailScriptObject))
    OG115_NO(bool isDead(RetailScriptObject))
    OG115_NO(void showHighlight(RetailScriptObject, int32_t))
    OG115_NO(bool isPhotographed(RetailScriptObject))
    OG115_NO(int32_t metatype(RetailScriptObject))
    OG115_NO(void stop(RetailScriptObject))
    OG115_NO(float speed(RetailScriptObject))
    OG115_NO(RetailScriptVec3 position(RetailScriptObject))
    OG115_NO(RetailScriptQuaternion rotation(RetailScriptObject))
    OG115_NO(void setPosition(RetailScriptObject, const RetailScriptVec3&))
    OG115_NO(void setRotation(RetailScriptObject, const RetailScriptQuaternion&))
    OG115_NO(RetailScriptVec3 front(RetailScriptObject))
    OG115_NO(uint16_t materialId(RetailScriptObject))
    OG115_NO(uint16_t triangleId(RetailScriptObject))
    OG115_NO(void initPhysics(RetailScriptObject, uint16_t, uint16_t, const RetailScriptVec3&))
    OG115_NO(bool sceneNodeVisible(RetailScriptObject))
    OG115_NO(uint32_t objectFlags(RetailScriptObject))
    OG115_NO(void setObjectFlags(RetailScriptObject, uint32_t))
    OG115_NO(void setAnimation(RetailScriptObject, const std::string&, int32_t, bool, bool, bool))
    OG115_NO(void setNextAnimation(RetailScriptObject, const std::string&, int32_t, bool, bool, bool))
    OG115_NO(void setNextAnimationIndex(RetailScriptObject, int32_t, int32_t, bool, bool, bool))
    OG115_NO(void setAnimationSpeedMultiplier(RetailScriptObject, int32_t))
    OG115_NO(RetailScriptObject vehicle(RetailScriptObject))
    OG115_NO(uint32_t movementFlags(RetailScriptObject))
    OG115_NO(void walkToLocation(RetailScriptObject, const RetailScriptVec3&))
    OG115_NO(void runToLocation(RetailScriptObject, const RetailScriptVec3&))
    OG115_NO(void setTurnDirection(RetailScriptObject, const RetailScriptVec3&))
    OG115_NO(void startTurn(RetailScriptObject, float))
    OG115_NO(void initInVehicle(RetailScriptObject, RetailScriptObject))
    OG115_NO(void goToVehicle(RetailScriptObject, RetailScriptObject, bool, bool, bool, bool))
    OG115_NO(void getOutOfVehicle(RetailScriptObject, bool, bool))
    OG115_NO(void setFollowTarget(RetailScriptObject, RetailScriptObject))
    OG115_NO(void setHealth(RetailScriptObject, int32_t))
    OG115_NO(void setTarget(RetailScriptObject, RetailScriptObject))
    OG115_NO(uint32_t npcFlags(RetailScriptObject))
    OG115_NO(void setNpcFlags(RetailScriptObject, uint32_t))
    OG115_NO(int32_t npcFaction(RetailScriptObject))
    OG115_NO(void setNpcFaction(RetailScriptObject, int32_t))
    OG115_NO(uint32_t npcCategory(RetailScriptObject))
    OG115_NO(void setNpcSearchOrigin(RetailScriptObject, const RetailScriptVec3&))
    OG115_NO(void setNpcChaseVehicle(RetailScriptObject, RetailScriptObject))
    OG115_NO(void npcSetWeapon(RetailScriptObject, int32_t))
    OG115_NO(void npcEquipWeapon(RetailScriptObject, bool, bool))
    OG115_NO(void npcSetPath(RetailScriptObject, RetailScriptObject))
    OG115_NO(RetailScriptObject npcPath(RetailScriptObject))
    OG115_NO(int32_t npcWaypoint(RetailScriptObject))
    OG115_NO(void npcLoopPath(RetailScriptObject, bool))
    OG115_NO(void npcTagForKill(RetailScriptObject, bool))
    OG115_NO(void npcAttackTarget(RetailScriptObject, RetailScriptObject))
    OG115_NO(uint32_t vehicleFlags(RetailScriptObject))
    OG115_NO(void setVehicleFlags(RetailScriptObject, uint32_t))
    OG115_NO(void setVehicleAiTarget(RetailScriptObject, RetailScriptObject))
    OG115_NO(float vehicleCruiseSpeed(RetailScriptObject))
    OG115_NO(void setVehicleTargetSpeed(RetailScriptObject, float))
    OG115_NO(int32_t vehicleAiState(RetailScriptObject))
    OG115_NO(bool vehicleExploding(RetailScriptObject))
    OG115_NO(bool vehicleExplosionFinished(RetailScriptObject))
    OG115_NO(uint8_t vehicleEventFlags(RetailScriptObject))
    OG115_NO(void setVehicleEventFlags(RetailScriptObject, uint8_t))
    OG115_NO(std::array<bool, 4> vehicleWheelContacts(RetailScriptObject))
    OG115_NO(float vehicleSkid(RetailScriptObject))
    OG115_NO(RetailScriptObject vehiclePath(RetailScriptObject))
    OG115_NO(int32_t vehicleWaypoint(RetailScriptObject))
    OG115_NO(void vehicleSetPath(RetailScriptObject, RetailScriptObject))
    OG115_NO(void vehicleLoopPath(RetailScriptObject, bool))
    OG115_NO(void vehicleTagForKill(RetailScriptObject, bool))
    OG115_NO(void vehicleSetSpeed(RetailScriptObject))
    OG115_NO(void vehicleDriveTo(RetailScriptObject, const RetailScriptVec3&, bool))
    OG115_NO(void vehicleExplode(RetailScriptObject))
    OG115_NO(void vehicleStartDriving(RetailScriptObject))
    OG115_NO(float vehicleHealth(RetailScriptObject))
    OG115_NO(int32_t pathSize(RetailScriptObject))
    OG115_NO(int32_t checkpointRadius(RetailScriptObject))
    OG115_NO(int32_t checkpointMinimumWanted(RetailScriptObject))
    OG115_NO(int32_t checkpointMaximumWanted(RetailScriptObject))
    OG115_NO(bool checkpointStopsPlayer(RetailScriptObject))
    OG115_NO(void shopLock(RetailScriptObject))
    OG115_NO(void shopUnlock(RetailScriptObject))
    OG115_NO(void shopTrigger(RetailScriptObject, bool))
    OG115_NO(bool shopTriggered(RetailScriptObject))
    OG115_NO(RetailScriptObject lockTarget())
    OG115_NO(uint32_t playerFlags())
    OG115_NO(void setPlayerFlags(uint32_t))
    OG115_NO(void playerAddPhotoTarget(RetailScriptObject))
    OG115_NO(void playerAttack(bool))
    OG115_NO(void setPlayerPendingVehicle(RetailScriptObject))
    OG115_NO(void setPlayerCheckpointObject(RetailScriptObject))
    OG115_NO(int32_t playerCarState())
    OG115_NO(void setPlayerCarState(int32_t))
    OG115_NO(void playerInitDriving(bool))
    OG115_NO(void playerStopDriving(int32_t, bool))
    OG115_NO(void playerFinishedStopDriving())
    OG115_NO(void playerSwitchContext(int32_t, bool))
    OG115_NO(int32_t playerAmbientSound())
    OG115_NO(void aiAddNpc(RetailScriptObject, int32_t))
    OG115_NO(void aiAddVehicle(RetailScriptObject, int32_t))
    OG115_NO(void aiRemoveNpc(RetailScriptObject))
    OG115_NO(void aiRemoveVehicle(RetailScriptObject))
    OG115_NO(void setSceneCamera(RetailScriptObject))
    OG115_NO(void cameraEnterMode(int32_t, RetailScriptObject, float, int32_t))
    OG115_NO(void setTouchScreenInputs(bool))
    OG115_NO(void setTextId(int32_t, int32_t, int32_t*))
    OG115_NO(void setTextString(int32_t, const std::string&))
    OG115_NO(int32_t textId(int32_t))
    OG115_NO(void showDialogArrow())
    OG115_NO(void hideDialogArrow())
    OG115_NO(int32_t dialogBottomLimit())
    OG115_NO(void setTutorialIds(int32_t, int32_t))
    OG115_NO(void menuPopTo(const std::string&, bool, bool))
    OG115_NO(void menuPopAll(bool))
    OG115_NO(void menuPush(const std::string&, bool))
    OG115_NO(int32_t menuDepth())
    OG115_NO(int32_t menuStateDepth(const std::string&))
    OG115_NO(void pushBlockingTutorial())
    OG115_NO(void screenDimensions(int32_t&, int32_t&))
    OG115_NO(void hudLimitToWeapon(int32_t))
    OG115_NO(void hudSwitchWeapon(int32_t))
    OG115_NO(void hudShowSpyGauge(bool))
    OG115_NO(void hudSetSpyGauge(float))
    OG115_NO(void hudBlink(int32_t))
    OG115_NO(void hudShow())
    OG115_NO(void setIntroAnimation(int32_t))
    OG115_NO(void setDialogCharacterAnimation(int32_t))
    OG115_NO(int32_t unlockWeapon(int32_t))
    OG115_NO(int32_t weaponLimitedTo(int32_t))
    OG115_NO(void placeItem(int32_t, const RetailScriptVec3&))
    OG115_NO(void removeAllPlacedItems())
    OG115_NO(void setFactionAsEnemy(int32_t))
    OG115_NO(void recordEndChapter())
    OG115_NO(void controlLock())
    OG115_NO(void controlUnlock())
    OG115_NO(uint32_t lrand48())
    OG115_NO(void raiseNpcDespawn(RetailScriptObject))
    OG115_NO(void soundStop(int32_t, int32_t, int32_t))
    OG115_NO(void setSoundUnknown140(bool))
    OG115_NO(void soundPlayEx(int32_t, bool, float, int32_t, bool, float))
    OG115_NO(void soundPlayPriority(int32_t, bool))
    OG115_NO(int32_t wantedLevel())
    OG115_NO(void setWantedLevel(int32_t))
    OG115_NO(void processWantedLevel())
    OG115_NO(void storeWantedLevel())
    OG115_NO(void resetWantedLevel())
    OG115_NO(void lockWantedLevel(int32_t))
    OG115_NO(void unlockWantedLevel())
    OG115_NO(void restoreWantedLevel())
    OG115_NO(void raceReset())
    OG115_NO(bool raceEvaluate())
    OG115_NO(bool racePlayerWinner())
    OG115_NO(void raceReady())
    OG115_NO(void raceGo())
    OG115_NO(void raceSetPlayerPath(RetailScriptObject))
    OG115_NO(void raceAddOpponent(RetailScriptObject, RetailScriptObject, float))
    OG115_NO(int32_t missionState())
    OG115_NO(int32_t missionLastObjectiveText())
    OG115_NO(void missionUpdate(int32_t))
    OG115_NO(void missionStart(int32_t, int32_t))
    OG115_NO(void missionObjective(int32_t, bool))
    OG115_NO(void missionMessage(int32_t))
    OG115_NO(void missionOver())
    OG115_NO(void missionFail())
    OG115_NO(void missionClearConditions())
    OG115_NO(void missionResumeFadeOut())
    OG115_NO(void missionSkipFadeOut())
    OG115_NO(void missionRegisterCondition(const RetailScriptCondition&))
    OG115_NO(int32_t cinematicState())
    OG115_NO(void setManagerState(int32_t))
    OG115_NO(bool tutorialsEnabled())
    OG115_NO(bool screenPressed())
    OG115_NO(void moveObject(RetailScriptObject, RetailScriptObject))
    OG115_NO(void displayOnMinimap(RetailScriptObject, bool, bool))
#undef OG115_NO
};

void testScriptManagerUpdate()
{
    // ScriptManager::update source order (ScriptManager.cpp 0x0033f511, matched).
    std::vector<RetailScriptCommand> waits(1);
    waits[0].opcode = 57;
    waits[0].integers[1] = 20;
    RetailScriptVm vm({waits});
    CountingHost host;
    ManagerWorld world;
    host.log = &world.log;
    vm.bind(&host);
    vm.setState(0, RetailScriptVm::State::running, RetailScriptVm::anyContext);
    RetailScriptManager manager;

    // State 4 advances to 5 before the script loop; the loop runs after Mission::update.
    world.state = 4;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"checkScreenPress", "state 5", "missionUpdate 16"} &&
                vm.counter(0) == 20, "state 4 tick");
    world.log.clear();
    // State 1 waits for the bars animation; 2 then keeps unknown88.
    world.state = 1;
    world.barsOver = false;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"checkScreenPress", "bars 0", "barsUpdate", "missionUpdate 16"} &&
                world.state == 1 && vm.counter(0) == 4, "state 1 tick");
    world.log.clear();
    world.barsOver = true;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"checkScreenPress", "bars 0", "state 2", "missionUpdate 16", "saveGame"} &&
                vm.state(0) == RetailScriptVm::State::locked, "state 1 to 2 and Wait completion");
    world.log.clear();

    // Busted/wasted (flags240 0x4000 without 0x2000): failure this tick, rewind on the next.
    world.state = 0;
    vm.setState(0, RetailScriptVm::State::running, RetailScriptVm::anyContext);
    world.flags = 0x4000;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"failure"} && manager.failure() == 5 && vm.counter(0) == -1,
            "failure detection");
    world.log.clear();
    world.flags = 0;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"missionIdle", "missionUpdate 16"} && manager.failure() == 0 &&
                vm.counter(0) == 20, "failure rewind then scripts run in the same tick");
    world.log.clear();

    // Paused: nothing runs; pause hides an active achievement widget.
    world.newAchievement = true;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"missionUpdate 16", "achievement"} &&
                manager.achievementTimer() == 4984, "achievement popup");
    world.log.clear();
    manager.pause(world);
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"hideAchievement"} && manager.isPaused() &&
                manager.achievementTimer() == 0, "pause");
    manager.resume();
    world.log.clear();

    // playerDrives starts the 3 s vehicle-name animation; the timer runs out through the update.
    manager.playerDrives(world, 4, false);
    require(world.log == std::vector<std::string>{"nameAnim 25"} && manager.vehicleNameTimer() == 3000, "playerDrives");
    world.log.clear();
    manager.update(vm, world, 2000);
    manager.update(vm, world, 1000);
    require(world.log == std::vector<std::string>{"nameUpdate 2000", "missionUpdate 2000", "saveGame", "setText 0 -1",
                                                  "nameAnim -1", "missionUpdate 1000"} &&
                manager.vehicleNameTimer() == 0, "vehicle name timer");
    world.log.clear();
    world.tutorials = world.weaponVisible = true;
    manager.update(vm, world, 16);
    require(world.log == std::vector<std::string>{"missionUpdate 16", "weaponTutorial"}, "weapon tutorial hint");
    vm.bind(nullptr);
}
}

int main(int argc, char** argv)
{
    try {
        testOracleSequence();
        testThrowingReceiver();
        testDestroyedPendingReceiver();
        testCapacity();
        testWaitTiming();
        testUnboundHost();
        testFusedCommands();
        testCheckpointCompletion();
    testStopObjectAndCarCheckpoint();
        testCheckpointMarkerBinding();
        testScriptManagerUpdate();
        if (argc == 3 && std::string(argv[1]) == "--assets") testRetailOpening(argv[2]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_events: all checks passed\n";
    return 0;
}
