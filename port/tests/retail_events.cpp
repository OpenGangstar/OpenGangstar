// OG-115 EventManager tests. Every expected trace and state below was produced
// by executing the original ARM EventManager functions (0x00354664-0x00354a80)
// from the retail libsanangeles.so under unicorn with recording receivers and
// events (og115_events_oracle.py, see SCRIPT_VM.md "EventManager").
#include "retail_events.h"
#include "filesystem.h"
#include "retail_mission.h"
#include "retail_script_vm.h"
#include "retail_game_object_manager.h"
#include "world_host_script_host_rig.h"

#include <algorithm>
#include <array>
#include <cstddef>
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
// ---- script commands on the session's interpreter (OG-115) ----

using script_rig::ScriptHostRig;
using script_rig::scriptPayload;

constexpr int32_t anyLength = 16; // milliseconds of an update whose length no command here reads

void testWaitTiming()
{
    // OG-114 oracle: Wait(400) at 100 ms ticks completes on the 6th call (the first call only
    // loads the counter). The retired native interpreter completed it on the 5th.
    ScriptHostRig rig;
    const auto scripts = rig.run({{{57, scriptPayload(400)}}});
    for (int call = 1; call <= 6; ++call) {
        require(scripts->state(0) == RetailScriptState::active, "Wait finished before call " + std::to_string(call));
        scripts->vm().executeRunningScripts(100);
        require(scripts->vm().counter(0) == (call < 6 ? 400 - 100 * (call - 1) : -1), "Wait counter");
    }
    require(scripts->state(0) == RetailScriptState::locked && rig.k37->saves == 1 && rig.k37->refreshes == 1,
            "Wait(400) did not finish on the 6th 100 ms call");
    // Wait(0) completes on the 2nd call.
    const auto zero = rig.run({{{57, scriptPayload(0)}}});
    zero->vm().executeRunningScripts(anyLength);
    require(zero->state(0) == RetailScriptState::active, "Wait(0) finished on its first call");
    zero->vm().executeRunningScripts(anyLength);
    require(zero->state(0) == RetailScriptState::locked, "Wait(0) did not finish on its second call");
}

void testObjectiveWithoutMission()
{
    // MissionObjective without a Mission: ScriptManager::missionObjective 0x33e8d5 tests +0x3c and does nothing.
    ScriptHostRig rig;
    rig.missionLoaded = false;
    const auto scripts = rig.run({{{66, scriptPayload(16398)}}});
    scripts->vm().executeRunningScripts(anyLength);
    require(scripts->state(0) == RetailScriptState::locked && rig.log.rows.empty() && rig.text.currentMessage == -1 &&
                rig.text.hudRequests == 0,
            "MissionObjective without a Mission did something");
}

void testWaitShot()
{
    // WaitShot (88, 0x33a484) reads the vt+0x68 isPhotographed of its target on every update: an NPC's is +356 bit 17
    // (0x2fd46d), a Vehicle's +344 bit 15 (0x307b45), any other LevelObject's is false (0x2f1441). Then the highlight
    // and the point on the map go.
    ScriptHostRig rig;
    auto& person = rig.npc("Target");
    auto& car = rig.vehicle("Car");
    rig.marker("Place");
    const auto shot = [&](const char* name, const std::function<void()>& photograph) {
        const auto scripts = rig.run({{{88, scriptPayload(name)}}});
        rig.log.take();
        for (int frame = 0; frame < 3; ++frame) scripts->vm().executeRunningScripts(anyLength);
        require(scripts->state(0) == RetailScriptState::active && rig.log.take().empty(),
                std::string("WaitShot did not wait for the photograph of ") + name);
        if (!photograph) return;
        photograph();
        scripts->vm().executeRunningScripts(anyLength);
        const auto rows = rig.log.take();
        require(scripts->state(0) == RetailScriptState::locked && rows.size() >= 2 &&
                    rows[0] == std::string("showHighlight ") + name + " -1" &&
                    rows[1] == std::string("displayOnMinimap ") + name + " 0",
                std::string("WaitShot did not end at the photograph of ") + name);
    };
    shot("Target", [&] { person.flags356Word() |= 0x20000u; });
    shot("Car", [&] { car.aiFlags() |= 0x8000u; });
    shot("Place", {});
}

void testCheckpointCompletion()
{
    // WaitCheckpoint (64) end to end: activation, completion inside the radius, the tail's
    // Mission::message(-1) and PlayerTest +312/+368/+372 stores, and the script's end.
    ScriptHostRig rig;
    auto& car = rig.vehicle("aLincoln_00");
    auto& gate = rig.checkpoint("Gate", {100, 200, 0}, 150, true);
    auto& missionText = rig.text;
    missionText.currentMessage = 0x4010; // an objective still in the box
    missionText.lastObjectiveText = 0x4010;
    auto& player = rig.ScriptRigBase::player->scriptState();
    const auto word = rig.ScriptRigBase::player->objectWords().word(&car);
    player.nearVehicle = word;
    player.moveToTarget = word;
    rig.placePlayer({1000, 200, 0});
    const auto scripts = rig.run({{{64, scriptPayload("Gate")}}});
    rig.log.take();
    scripts->vm().executeRunningScripts(anyLength);
    require(gate.enabled() && scripts->state(0) == RetailScriptState::active,
            "checkpoint did not activate and wait outside its radius");
    require(rig.log.take() == std::vector<std::string>{"enable Gate", "displayOnMinimap Gate 1"},
            "the calls of a waiting checkpoint differ");
    rig.placePlayer({150, 250, 0});
    scripts->vm().executeRunningScripts(anyLength);
    require(rig.log.take() == std::vector<std::string>{"displayOnMinimap Gate 0", "stop Player", "disable Gate"} &&
                !gate.enabled() && rig.k37->saves == 1 && scripts->state(0) == RetailScriptState::locked,
            "checkpoint completion did not stop the player, release the marker and finish");
    require(missionText.currentMessage == -1 && missionText.unknown8 == 0 && missionText.unknown12 == 0 && missionText.hud.textId == -1 &&
                missionText.hud.durationMs == 0 && missionText.hud.slot == 9 && missionText.hudRequests == 1 &&
                missionText.lastObjectiveText == 0x4010 && !player.nearVehicle && !player.moveToTarget,
            "Mission::message(-1) or the PlayerTest +312/+368 stores differ");
    // Mission::message(id) shows the box for 3 s and plays sound 224 only when the id changes.
    const auto objective = rig.run({{{66, scriptPayload(0x4011)}, {66, scriptPayload(0x4011)}}});
    objective->vm().executeRunningScripts(anyLength);
    require(rig.log.take() == std::vector<std::string>{"sound 224"} && objective->state(0) == RetailScriptState::locked &&
                missionText.currentMessage == 0x4011 && missionText.lastObjectiveText == 0x4011 && missionText.hud.textId == 0x4011 &&
                missionText.hud.durationMs == 3000 && missionText.unknown8 == 3000 && missionText.hudRequests == 3,
            "Mission::objective/message state or sound 224 differ");
}

void testStopObjectAndCarCheckpoint()
{
    // OG-174: StopObject (99, 0x33a280) is findObject + LevelObject::Stop (vtable +0x70); it never
    // exits a vehicle (ActorGetOut is opcode 39, 0x33af0c).
    ScriptHostRig rig;
    auto& van = rig.vehicle("aVan_00", {120, 210, 0}, 0);
    rig.seatPlayer(&van);
    const auto stop = rig.run({{{99, scriptPayload("aVan_00")}}});
    rig.log.take();
    stop->vm().executeRunningScripts(anyLength);
    require(rig.log.take() == std::vector<std::string>{"stop aVan_00"} && stop->state(0) == RetailScriptState::locked &&
                (rig.ScriptRigBase::player->movementState().movementFlags & 0x400u) != 0,
            "StopObject did not stop the van, or the player left it");
    rig.seatPlayer(nullptr);

    // WaitCheckpointCar (105, metatype 23) with the player out of the required car: the checkpoint
    // is disabled and the car highlighted. Seated, the command tests isEnabled of the checkpoint it
    // disabled, enables it again and completes.
    auto& gate = rig.checkpoint("Gate", {100, 200, 0}, 150, true, 23);
    rig.placePlayer({120, 210, 0});
    const auto drive = rig.run({{{105, scriptPayload("Gate", "aVan_00")}}});
    rig.k33.recordHighlights = true;
    rig.log.take();
    drive->vm().executeRunningScripts(anyLength);
    require(rig.log.take() == std::vector<std::string>{"enable Gate", "showHighlight aVan_00 1", "displayOnMinimap aVan_00 1",
                                                       "disable Gate", "displayOnMinimap Gate 0", "sound 224"} &&
                !gate.enabled() && drive->state(0) == RetailScriptState::active && rig.text.currentMessage == 0x3023,
            "WaitCheckpointCar on foot did not hide the checkpoint, highlight the van and show 0x3023");
    rig.seatPlayer(&van);
    drive->vm().executeRunningScripts(anyLength);
    require(rig.log.take() == std::vector<std::string>{"showHighlight aVan_00 -1", "displayOnMinimap aVan_00 0", "enable Gate",
                                                       "displayOnMinimap Gate 0", "stop Player", "stop his aVan_00",
                                                       "disable Gate"} &&
                !gate.enabled() && drive->state(0) == RetailScriptState::locked,
            "WaitCheckpointCar did not re-enable its released checkpoint and complete in the van");
    rig.seatPlayer(nullptr);
}

// OG-500: WaitCheckpointCar (105). On a metatype 23 checkpoint the player leaving the car disables it, and every later
// frame on foot finds it disabled (LevelObject::isEnabled 0x31683d) and does not disable it again; seated again outside
// the radius the checkpoint is enabled again; inside it completes. On a plain checkpoint (scripts 19 / 20: metatype 18)
// case 105 is case 64: no car test, no disable while on foot.
void testCarCheckpointKinds()
{
    for (const int32_t metatype : {23, 18}) {
        ScriptHostRig rig;
        rig.k33.recordHighlights = true;
        auto& gate = rig.checkpoint("Gate", {100, 200, 0}, 150, true, metatype);
        auto& car = rig.vehicle("aLincoln_00", {1000, 2000, 0}, 0);
        rig.placePlayer({1000, 2000, 0});
        rig.seatPlayer(&car);
        const auto drive = rig.run({{{105, scriptPayload("Gate", "aLincoln_00")}}});
        const auto tick = [&] {
            rig.log.take();
            drive->vm().executeRunningScripts(anyLength);
            const auto rows = rig.log.take();
            const auto count = [&](const char* row) { return std::count(rows.begin(), rows.end(), row); };
            return std::array<std::ptrdiff_t, 2>{count("enable Gate"), count("disable Gate")};
        };
        using Calls = std::array<std::ptrdiff_t, 2>;
        require(tick() == Calls{1, 0} && gate.enabled() && drive->state(0) == RetailScriptState::active,
                "WaitCheckpointCar seated did not enable its checkpoint");
        rig.seatPlayer(nullptr);
        for (int frame = 0; frame < 4; ++frame) {
            const Calls expected{0, metatype == 23 && frame == 0 ? 1 : 0};
            require(tick() == expected && gate.enabled() == (metatype != 23) && drive->state(0) == RetailScriptState::active,
                    metatype == 23 ? "WaitCheckpointCar on foot did not disable its checkpoint once"
                                   : "WaitCheckpointCar on a plain checkpoint tested the car or disabled it on foot");
        }
        rig.seatPlayer(&car);
        require(tick() == Calls{metatype == 23 ? 1 : 0, 0} && gate.enabled() && drive->state(0) == RetailScriptState::active,
                "WaitCheckpointCar seated again did not enable its checkpoint again");
        car.setPosition({120, 210, 0});
        rig.placePlayer({120, 210, 0});
        require(tick() == Calls{0, 1} && !gate.enabled() && drive->state(0) == RetailScriptState::locked,
                "WaitCheckpointCar did not complete at its checkpoint in the car");
        rig.seatPlayer(nullptr);
    }
}

// An NPC whose vt+0xd0 is recorded: the walk itself needs the weapon in its hand (tests/retail_npc.cpp has its oracle).
struct Walker final : RetailNpc {
    using RetailNpc::RetailNpc;
    script_rig::HostLog* log = nullptr;
    void walkToLocation(const Point& p) override
    {
        log->add("walkTo " + std::string(name()) + " " + script_rig::shortNumber(p[0]) + " " + script_rig::shortNumber(p[1]) +
                 " " + script_rig::shortNumber(p[2]));
    }
};

void testFusedCommands()
{
    // SetAnim2, ActorWalkTo, ActorWalkPath (34) and ActorRunPath (35) run once each, in order.
    ScriptHostRig rig;
    auto& juan = rig.placed(rig.make<Walker>(rig.peopleWorld), rig.record("Juan_00", 5, {}, 1, -1));
    juan.log = &rig.log;
    rig.marker("Marker_A", {500, 0, 0});
    rig.path("Path_A");
    rig.path("Path_B");
    const auto walkFlag = [&](std::vector<CityScriptCommand> commands, bool before) {
        auto& flags = juan.flags356Word();
        flags = before ? flags | 0x8000u : flags & ~0x8000u;
        const auto scripts = rig.run({std::move(commands)});
        rig.log.take();
        const int refreshes = rig.k37->refreshes;
        scripts->vm().executeRunningScripts(anyLength);
        require(scripts->state(0) == RetailScriptState::locked, "the path commands wait");
        return std::pair{(juan.flags356Word() & 0x8000u) != 0, rig.k37->refreshes - refreshes};
    };
    const auto all = walkFlag({{7, scriptPayload("cut_talk", "move_idle", "Juan_00")},
                               {25, scriptPayload("Juan_00", "Marker_A")},
                               {34, scriptPayload("Juan_00", "Path_A")},
                               {35, scriptPayload("Juan_00", "Path_B")}},
                              false);
    std::vector<std::string> calls;
    for (auto& row : rig.log.take())
        if (row.rfind("front ", 0) != 0 && row.rfind("direction ", 0) != 0) calls.push_back(std::move(row));
    require(calls == std::vector<std::string>{"setAnimation Juan_00 cut_talk 1 000", "setNextAnimation Juan_00 move_idle 1 000",
                                              "walkTo Juan_00 500 0 0",
                                              "setNextAnimation Juan_00 -1 1 000", "setPathToFollow Juan_00 Path_A",
                                              "removeAI Juan_00", "addAI Juan_00 1", "setNextAnimation Juan_00 -1 1 000",
                                              "setPathToFollow Juan_00 Path_B", "removeAI Juan_00", "addAI Juan_00 1"},
            "the four commands did not run once each, in order");
    require(all.second == 4 && all.first, "35 did not leave NPC +356 bit 0x8000 (run) or an event refresh is missing");
    // NPC +356 bit 0x8000: 34 clears it (walk path), 35 sets it (run path).
    require(!walkFlag({{34, scriptPayload("Juan_00", "Path_A")}}, true).first, "34 is not the walk path");
    require(walkFlag({{35, scriptPayload("Juan_00", "Path_A")}}, false).first, "35 is not the run path");
}

// ---- the retail level objects through the session's GameObjectManager and LevelObject::Load

struct RetailRecords final : RetailGameObjectFactory {
    // The kind that LoadGameObject dispatched to, by its tag, and the fields that Checkpoint::Load kept.
    std::map<RetailLevelObject*, int32_t> kind;
    std::map<RetailLevelObject*, RetailScriptCheckpointFields> checkpoints;
    RetailLevelObjectFactory& scenes;
    explicit RetailRecords(RetailLevelObjectFactory& factory) : scenes(factory) {}
    std::shared_ptr<RetailLevelObject> plain(RetailLevelObjectWorld& world, CityGameObjectBasic basic, int32_t tag)
    {
        auto object = std::make_shared<RetailLevelObject>(world);
        basic.model.clear(); // the records are the subject, not their scenes
        basic.node.clear();
        object->load(std::move(basic), scenes);
        kind.emplace(object.get(), tag);
        return object;
    }
    std::shared_ptr<RetailLevelObject> gate(RetailLevelObjectWorld& world, RetailCheckpointRecord record, int32_t tag)
    {
        const auto fields = retailCheckpointLoad(record);
        auto object = plain(world, std::move(record.marker.basic), tag);
        checkpoints.emplace(object.get(), fields);
        return object;
    }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld& w, RetailVehicleRecord r) override { return plain(w, r.basic, 3); }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld& w, RetailWeaponRecord r) override { return plain(w, r.basic, 4); }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld& w, RetailNpcRecord r) override { return plain(w, r.basic, 5); }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld& w, RetailCheckpointRecord r) override { return gate(w, std::move(r), 6); }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld& w, RetailCheckpointRecord r) override { return gate(w, std::move(r), 13); }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld& w, RetailSceneCameraRecord r) override { return plain(w, r.basic, 7); }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld& w, RetailMarkerRecord r) override { return plain(w, r.basic, 10); }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld& w, RetailRocketRecord r) override { return plain(w, r.basic, 12); }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld& w, RetailPathRecord r) override { return plain(w, r.basic, 14); }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld& w, RetailItemRecord r) override { return plain(w, r.marker.basic, 15); }
    void createSpawnPoint(RetailLevelObjectWorld&, RetailSpawnPointRecord) override {}
};

void testRetailObjects(const char* root)
{
    ResourceFileSystem files(root);
    const auto city = loadCityAssets(files);
    const auto metatypes = loadCityMetatypeCatalog(files);
    ScriptHostRig rig;
    RetailLevelObjectTables tables;
    tables.setup();
    RetailRecords records(rig.factory);
    RetailGameObjectManager manager({tables, metatypes, rig.pools, rig.graph, rig.targets, rig.targets, rig.factory, records});
    for (const auto& district : city.districts) manager.load(district.objectsPath, district.objects);
    const auto find = [&](const std::string& name) -> RetailLevelObject& {
        for (const auto& [object, tag] : records.kind)
            if (object->name() && name == object->name()) return *object;
        throw std::runtime_error("missing retail object " + name);
    };
    const auto category = [&](const char* name) { return tables.category[static_cast<uint8_t>(find(name).metatype())]; };
    require(category("aLincoln_00") == 3 && category("Juan_00") == 5 && category("CheckpointWalk_c2m0") == 6 &&
                category("Marker_StoleCar_00") == 10,
            "retail s_type categories differ from the record types");
    require(records.checkpoints.at(&find("CheckpointWalk_c2m0")).radius > 0, "opening checkpoint lost its radius");
    // LevelObject::Load 0x316fed fills s_type at the first Load of a metatype: a metatype whose records disagree on
    // the type would make s_type depend on the load order. The retail data has none.
    size_t mismatched = 0;
    std::map<int32_t, int32_t> kindOfMetatype;
    for (const auto& [object, tag] : records.kind) {
        const auto metatype = object->metatype();
        if (metatype < 0) continue;
        const auto [it, inserted] = kindOfMetatype.emplace(metatype, tag);
        mismatched += !inserted && it->second != tag;
    }
    require(!records.checkpoints.empty() && mismatched == 0, "retail metatypes mix record types: " + std::to_string(mismatched));
    std::cout << "retail_events: " << records.kind.size() << " level objects, " << records.checkpoints.size()
              << " checkpoints loaded\n";
}

// The opening on the session's interpreter. ScriptManager::update's state switch (4 to 5, 6 to 0) runs before the scripts.
struct Opening {
    static constexpr uint32_t startup = 94, mission = 17;
    ScriptHostRig rig;
    std::unique_ptr<RetailScriptExecution> scripts;
    explicit Opening(const CityScriptProgram& program, std::vector<CityMissionDefinition> missions)
    {
        rig.missionObject.load(std::move(missions));
        rig.sceneCamera("SceneCamera_C2M0_07", {7, 0, 0});
        rig.sceneCamera("SceneCamera_C2M0_08", {8, 0, 0});
        rig.k36.scene = [this] {
            const auto& scene = rig.cameraManager.sceneCamera;
            return !scene ? std::string("none") : "SceneCamera_C2M0_0" + script_rig::shortNumber(scene->position[0]);
        };
        scripts = rig.run(program, std::nullopt);
        scripts->reset(0, false, startup);
        rig.cameraManager.setTouchScreenInputs(true);
        rig.log.take();
    }
    void advance()
    {
        if (rig.manager.state == 4) rig.manager.state = 5;
        if (rig.manager.state == 6) rig.manager.state = 0;
        const int saves = rig.k37->saves;
        scripts->vm().execute(startup, 16);
        if (rig.k37->saves != saves) rig.log.add("save");
        for (auto& row : rig.log.take())
            if (row != "controlLock") trace.push_back(std::move(row)); // the fades lock the controls on every update
            else ++locks;
    }
    // ScriptManager::skipCutscene's stores for the scripts (0x33d3f1). The state 3 / 6 that takes them back is
    // ScriptManager::setState's, which has its oracle in tests/world_host_script_manager.cpp.
    void skip()
    {
        scripts->vm().skipBlockingCommands();
        scripts->worldFields().cutsceneSkipped = true;
    }
    std::vector<std::string> trace;
    int locks = 0;
    int32_t fade() const { return scripts->vm().manager().fadeIntensity; }
};

void testRetailOpening(const char* root)
{
    testRetailObjects(root);
    ResourceFileSystem files(root);
    const auto program = loadCityScriptProgram(files);
    const auto missions = loadCityMissions(files);
    {
        Opening opening(program, missions);
        auto& scripts = *opening.scripts;
        int ticks = 0;
        bool sawVisible = false;
        while (scripts.state(Opening::startup) != RetailScriptState::locked && ticks < 2500) {
            opening.advance();
            sawVisible |= opening.fade() == 0;
            ++ticks;
        }
        // 1 tick to enter state 4, FadeIn 2000 (126 ticks), Wait 2000/5000/7000 (126/313/438 ticks,
        // each one tick longer than the retired interpreter), FadeOut 2000, and the state-6 tick.
        require(ticks == 1132, "startup script 94 handed off after " + std::to_string(ticks) + " ticks, not 1132");
        const std::vector<std::string> expected{
            "popTo Tutorial 11", "setState 4", "camera 3 NULL 0 SceneCamera_C2M0_08", "camera 3 NULL 20 SceneCamera_C2M0_07",
            "playEx 4", "introAnimation 1", "introAnimation -1", "soundStop 4", "setState 6", "save"};
        require(opening.trace == expected && opening.locks == 252, "startup host trace differs");
        require(sawVisible && opening.fade() == 255 && scripts.state(Opening::mission) == RetailScriptState::active,
                "startup fades or UnlockScript(17) differ");
        auto& mission = opening.rig.missionObject;
        require(mission.fields().skipFade && !opening.rig.cameraManager.touchScreenInputsEnabled(),
                "startup FadeOut/CamSet fields differ");
        // beginMission: script 17 runs FadeOut(0) and blocks in MissionStart.
        scripts.vm().execute(Opening::mission, 0);
        // Mission::start 0x3363d1 with duration -1 and the skipped fade: straight to state 2 with the title for 3000 ms.
        require(mission.fields().currentMissionId == 0 && mission.getState() == 2 && opening.rig.text.unknown8 == 3000 &&
                    opening.fade() == 255 && scripts.vm().commandIndex(Opening::mission) == 1 &&
                    scripts.state(Opening::mission) == RetailScriptState::active,
                "script 17 did not select mission 0 and block in MissionStart");
    }
    {
        // Skip: the first update enters state 4; the skip then finishes the startup in the next one.
        Opening opening(program, missions);
        auto& scripts = *opening.scripts;
        opening.advance();
        require(scripts.state(Opening::startup) == RetailScriptState::active, "skip finished before the cinematic began");
        opening.trace.clear();
        opening.skip();
        opening.advance();
        const std::vector<std::string> expected{
            "camera 3 NULL 0 SceneCamera_C2M0_08", "camera 3 NULL 0 SceneCamera_C2M0_07", "introAnimation 1",
            "introAnimation -1", "soundStop 4", "setState 6", "setState 0", "save"};
        require(opening.trace == expected && scripts.state(Opening::startup) == RetailScriptState::locked &&
                    opening.fade() == 255 && opening.rig.manager.state == 0,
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
        testObjectiveWithoutMission();
        testWaitShot();
        testFusedCommands();
        testCheckpointCompletion();
        testStopObjectAndCarCheckpoint();
        testCarCheckpointKinds();
        testScriptManagerUpdate();
        if (argc == 3 && std::string(argv[1]) == "--assets") testRetailOpening(argv[2]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_events: all checks passed\n";
    return 0;
}
