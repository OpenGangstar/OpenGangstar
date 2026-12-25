// OG-278: the WantedLevelManager's IEventReceiver (RetailWantedEventReceiver, retail_session.h) — the
// session's wantedReceiver() — and the payload fields WantedLevelManager::onEvent 0x343141 reads of the
// events the native producers raise (retailWantedEventFields).
//
// 1. Original traces. Every script of retail_wanted_original.inc and world_host_wanted_tutorial_original.inc
//    (the libsanangeles.so WantedLevelManager.cpp text executed under unicorn by
//    port/build/reviews/OG-121/tools/og121_oracle.py, which drives onEvent with an event whose getEventID,
//    +8 word and EvNPC +12 NPC +428 word are the step's) is replayed with each event step delivered as the
//    native producers build it: a RetailAiEvent {id +4, value +8, subject +12} raised on a real
//    RetailEventManager, to which only the manager's own constructor attached the receiver (EvPlayer 22,
//    EvNPC 16, EvNPCVehicle 19). An EvNPC carries a real RetailNpc whose +428 (NPC::Load's category) is
//    the step's. A default-id step ("other") is delivered as a plain IEvent through the receiver's slot
//    +8, as the oracle calls onEvent: the switch default reads no payload word. Each step's ordered callee
//    sequence (EventManager raise 23 / 24 through the same manager, attach / detach of the receiver, the
//    tutorial, AchievementManager and printf calls), the WantedMeter +76 / +80 words and the manager
//    fields +8..+79 must equal the original's.
// 2. Producers: NPC::notifyTargeted 0x2fedad (K17 retailNpcNotifyTargeted, EvNPC 4 with the NPC) and the
//    AI's EventManager binding (K21 RetailAiEventManagerBinding: CopController::switchState 0x3412da's
//    EvPlayer 4) reach the manager with their fields.
// 3. Strict stops: an EvNPC / EvNPCVehicle / EvPlayer that is not a RetailAiEvent, a NULL EvNPC +12, an
//    EvNPC +12 that is not a Character and an NPC whose +428 NPC::Load has not written throw before the
//    manager changes.
#include "retail_session.h"

#include "metatype_loader.h"
#include "retail_actor_graph.h"
#include "retail_ai.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_game_object_list.h"
#include "retail_level_object.h"
#include "retail_npc.h"
#include "retail_scene_pool.h"
#include "retail_wanted.h"
#include "retail_weapon.h"
#include "world_host_targets.h"
#include "world_session_strict_hosts.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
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
// The .inc's WantedMeter draw cases (not replayed here: the meter is K11's, checked by retail_wanted).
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
using Calls = std::vector<std::array<int32_t, 3>>;

int checks = 0;

void require(bool ok, const std::string &what) {
    if (!ok) throw std::runtime_error(what);
    ++checks;
}

template <class F> std::string thrown(F &&f) {
    try {
        f();
    } catch (const std::logic_error &e) {
        return e.what();
    }
    return "";
}

uint64_t bits(double v) {
    uint64_t out;
    std::memcpy(&out, &v, sizeof out);
    return out;
}

// ---- the LevelObject / Character / NPC world a RetailNpc is constructed in (genuine owners; every
// host the cases do not reach is the generated strict host).
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the OG-278 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the OG-278 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct Random final : RetailRandomPositionSource {
    std::int32_t lrand48() override { throw std::logic_error("lrand48 is not reached by the OG-278 cases."); }
};

struct NpcRig {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    RetailCharacterGlobals characterGlobals;
    StrictCharacterHost characterHost;
    Random random;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailNpcGlobals npcGlobals;
    StrictNpcHost npcHost;
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    RetailNpcWorld npcWorld{character, npcGlobals, npcHost};

    NpcRig() { tables.setup(); }
    // An NPC whose +428 NPC::Load 0x2fdcfd wrote. Never destroyed: its D2 (NPC::clean) reaches the strict
    // K17 owners, which these cases do not compose.
    RetailNpc &npc(std::int32_t category) {
        auto &owned = *new std::shared_ptr<RetailNpc>(std::make_shared<RetailNpc>(npcWorld));
        owned->setCategory428(category);
        return *owned;
    }
    RetailNpc &unloadedNpc() { return **new std::shared_ptr<RetailNpc>(std::make_shared<RetailNpc>(npcWorld)); }
    RetailLevelObject &plain() {
        return **new std::shared_ptr<RetailLevelObject>(std::make_shared<RetailLevelObject>(level));
    }
};

// ---- the WantedLevelManager callees outside WantedLevelManager.cpp, recorded in the oracle's call kinds.
// The EventManager raise / attach / detach go to the one real RetailEventManager with the receiver under
// test (the K32 RetailWorldWantedHost does the same over the session's EventManager); the WantedMeter
// words are CHudManager +164's inline stores (setWantedLevel keeps values <= 5, resetTimer +80 = 0).
struct RecordingHost final : RetailWantedHost {
    RetailEventManager &events;
    RetailEventReceiver *receiver = nullptr;
    Calls calls;
    uint32_t meterLevel = 0, meterTimer = 0;
    bool cinematicState = false, tutorialsArmed = false; // the oracle's zeroed ScriptManager +16 / +78
    int32_t contextWord = 0;
    explicit RecordingHost(RetailEventManager &m) : events(m) {}

    void raise(int32_t eventId) override { events.raise(RetailEvent(eventId)); } // recorded by the listener
    void attach(int32_t eventId) override {
        calls.push_back({Kind::attach, eventId, 1});
        events.attach(eventId, receiver);
    }
    void detach(int32_t eventId) override {
        calls.push_back({Kind::detach, eventId, 1});
        events.detach(eventId, receiver);
    }
    void meterSetWantedLevel(uint32_t value) override {
        if (value <= 5) meterLevel = value;
    }
    void meterResetTimer() override { meterTimer = 0; }
    void meterSetTimer(uint32_t value) override { meterTimer = value; }
    bool inCinematic() override { return cinematicState; }
    bool scriptTutorialsArmed() override { return tutorialsArmed; }
    void showWantedTutorial(int32_t title, int32_t text) override {
        calls.push_back({tutorialIds, title, text});
        calls.push_back({pushTutorial, 1, 0});
    }
    int32_t playerContextWord() override { return contextWord; }
    void recordWantedLevel(int32_t value) override { calls.push_back({recordLevel, value, 0}); }
    void recordBadgesEscaped(int32_t count) override { calls.push_back({recordEscaped, count, 0}); }
    void copCountMessage(int32_t kind, int32_t count) override { calls.push_back({print, kind, count}); }
};
// EvWantedLevelChanged / EvWantedEscaped as EventManager::raise delivers them.
struct RaiseListener final : RetailEventReceiver {
    Calls *calls = nullptr;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        calls->push_back({raise, event.eventId(), 0});
    }
};

std::set<int32_t> attachedIds(RetailEventManager &manager, RetailEventReceiver &receiver) {
    manager.refresh();
    std::set<int32_t> out;
    for (int32_t g = 0; g < manager.groupCount(); ++g)
        for (auto *r : manager.receivers(g))
            if (r == &receiver) out.insert(manager.groupEventId(g));
    return out;
}

struct Delivered {
    size_t player = 0, npc = 0, vehicle = 0, other = 0;
};

void replayScript(const std::vector<OriginalWantedStep> &steps, const std::string &name, NpcRig &rig, Delivered &d) {
    RetailEventManager events;
    RecordingHost host(events);
    RaiseListener listener;
    listener.calls = &host.calls;
    events.attach(retailWantedEvLevelChanged, &listener);
    events.attach(retailWantedEvEscaped, &listener);
    RetailWantedState state;
    state.bindHost(&host);
    RetailWantedEventReceiver receiver(state);
    host.receiver = &receiver;
    auto &m = state.manager();
    std::set<int32_t> expectedAttached;
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto &s = steps[i];
        const auto w = name + " step " + std::to_string(i);
        host.calls.clear();
        switch (s.op) {
        case ctor: m = {}; m.construct(host); break;
        case player:
            events.raise(RetailAiEvent(retailWantedEvPlayer, s.a, nullptr)); // EvPlayer {state +8}
            ++d.player;
            break;
        case npc:
            events.raise(RetailAiEvent(retailWantedEvNpc, s.a, &rig.npc(s.b))); // EvNPC {state +8, NPC +12}
            ++d.npc;
            break;
        case vehicle:
            events.raise(RetailAiEvent(retailWantedEvNpcVehicle, s.a, nullptr)); // EvNPCVehicle {type +8}
            ++d.vehicle;
            break;
        case other:
            require(s.b == 0, w + ": an oracle default-id step with a +8 word");
            receiver.onEvent(RetailEvent(s.a), events); // IEvent slot +8: getEventID only
            ++d.other;
            break;
        case update: state.update(double(s.a)); break;
        case store: m.storeWantedLevel(); break;
        case lockOp: m.lock(s.a); break;
        case unlockOp: m.unlock(); break;
        case restore: m.restoreWantedLevel(host); break;
        case reset: state.resetWantedLevel(); break;
        case clean: m.clean(host); break;
        case set: state.setLevel(s.a); break;
        case process: m.processWantedLevel(host); break;
        case raw: m.level = s.a; break;
        case context: host.contextWord = s.a; break;
        case tuto: m.tutorialShown = s.a != 0; break;
        case cinematic: host.cinematicState = s.a != 0; break;
        case armed: host.tutorialsArmed = s.a != 0; break;
        default: throw std::runtime_error(w + ": unknown op");
        }
        for (const auto &c : s.calls) {
            if (c[0] == attach) expectedAttached.insert(c[1]);
            if (c[0] == detach) expectedAttached.erase(c[1]);
        }
        require(host.calls == s.calls, w + ": callee sequence differs from the original's");
        require(attachedIds(events, receiver) == expectedAttached, w + ": the receiver's EventManager attachments differ");
        require(host.meterLevel == uint32_t(s.tail[6]) && host.meterTimer == uint32_t(s.tail[7]),
                w + ": WantedMeter +76 / +80 differ");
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
    }
}

void originalScripts(NpcRig &rig) {
    Delivered d;
    size_t steps = 0;
    for (size_t si = 0; si < originalWantedScripts.size(); ++si) {
        replayScript(originalWantedScripts[si], "script " + std::to_string(si), rig, d);
        steps += originalWantedScripts[si].size();
    }
    for (size_t si = 0; si < originalWantedTutorialScripts.size(); ++si) {
        replayScript(originalWantedTutorialScripts[si], "armed tutorial script " + std::to_string(si), rig, d);
        steps += originalWantedTutorialScripts[si].size();
    }
    std::cout << "OG-278: " << originalWantedScripts.size() + originalWantedTutorialScripts.size()
              << " original scripts, " << steps << " steps; delivered EvPlayer " << d.player << ", EvNPC " << d.npc
              << ", EvNPCVehicle " << d.vehicle << ", default ids " << d.other << "\n";
    require(d.player >= 80 && d.npc >= 20 && d.vehicle >= 8 && d.other == 3,
            "the original traces cover every event kind the manager handles");
}

// A constructed manager over the recording host, with the receiver attached by the ctor.
struct Manager {
    RetailEventManager events;
    RecordingHost host{events};
    RetailWantedState state;
    RetailWantedEventReceiver receiver{state};
    Manager() {
        host.receiver = &receiver;
        state.bindHost(&host);
        state.manager().construct(host);
        events.refresh();
        host.calls.clear(); // the ctor's attach(22 / 16 / 19)
    }
};

bool sameManager(const RetailWantedLevelManager &a, const RetailWantedLevelManager &b) {
    return a.level == b.level && a.previousLevel == b.previousLevel && a.crimeCount == b.crimeCount &&
           a.assaultCount == b.assaultCount && a.copCount == b.copCount && a.startEscape == b.startEscape &&
           bits(a.escapeElapsedMs) == bits(b.escapeElapsedMs);
}

void producers(NpcRig &rig) {
    // K17: NPC::notifyTargeted(false) raises EvNPC(Untargeted 4, this). A category-3 cop's state 4 is
    // neither 18 nor 19: onEvent falls to the level table (0x343164) and _processWantedLevel.
    {
        Manager live, twin;
        auto &cop = rig.npc(3);
        live.state.manager().crimeCount = 2;
        twin.state.manager().crimeCount = 2;
        live.state.manager().level = 1;
        twin.state.manager().level = 1;
        retailNpcNotifyTargeted(cop, false, nullptr, nullptr, live.events,
                                [](RetailLevelObject *) { throw std::logic_error("untargeted stores no +312"); });
        twin.state.onEvent({retailWantedEvNpc, 4, 3});
        require(sameManager(live.state.manager(), twin.state.manager()) && live.host.calls == twin.host.calls,
                "K17 notifyTargeted EvNPC reaches onEvent with state 4 and the NPC's +428");
        require(live.state.manager().previousLevel == 1, "onEvent stored +12 = +8 first");
    }
    // A category-3 NPC's EvNPC 18 / 19 (the pursuit arrive / leave states) count foot cops; another
    // category returns at 0x3431bc without the level table.
    {
        Manager m;
        RetailAiEventManagerBinding k21(m.events);
        auto &cop = rig.npc(3);
        auto &civilian = rig.npc(1);
        k21.raise(RetailAiEvent(retailWantedEvNpc, 18, &cop));
        require(m.state.manager().copCount == 1 && m.state.manager().startEscape, "EvNPC 18 of a cop: +72 = 1, +76 = 1");
        require(m.host.calls == Calls{{print, 0, 1}}, "EvNPC 18 of a cop prints \"%i cops: +1 foot cop\"");
        m.host.calls.clear();
        m.state.manager().level = 4;
        k21.raise(RetailAiEvent(retailWantedEvNpc, 18, &civilian));
        require(m.state.manager().copCount == 1 && m.host.calls.empty() && m.state.manager().previousLevel == 4,
                "EvNPC of category 1 returns after the +12 store");
        k21.raise(RetailAiEvent(retailWantedEvNpc, 19, &cop));
        require(m.state.manager().copCount == 0, "EvNPC 19 of a cop: +72 = 0");
        // K21: CopController::switchState 0x3412da raises EvPlayer(4) through the AI's binding.
        m.host.calls.clear();
        m.state.manager().level = 0;
        k21.raise(RetailAiEvent(retailWantedEvPlayer, 4, nullptr));
        require(m.state.manager().level == 1, "EvPlayer 4 raises the level to 1");
        // K10 / K05: EvNPCVehicle {type +8, vehicle +12}: 18 / 19 count cop cars; PlayerTest::Update's
        // type 10 falls to the level table.
        k21.raise(RetailAiEvent(retailWantedEvNpcVehicle, 18, nullptr));
        require(m.state.manager().copCount == 1, "EvNPCVehicle 18: +1 cop car");
        k21.raise(RetailAiEvent(retailWantedEvNpcVehicle, 10, nullptr));
        require(m.state.manager().copCount == 1 && m.state.manager().level == 1, "EvNPCVehicle 10: no cop change");
    }
    // The fields read for each kind.
    {
        auto &cop = rig.npc(3);
        const auto npcFields = retailWantedEventFields(RetailAiEvent(16, 18, &cop));
        require(npcFields.id == 16 && npcFields.word8 == 18 && npcFields.npcCategory == 3, "EvNPC fields");
        const auto playerFields = retailWantedEventFields(RetailAiEvent(22, 7, nullptr));
        require(playerFields.id == 22 && playerFields.word8 == 7, "EvPlayer fields");
        const auto vehicleFields = retailWantedEventFields(RetailAiEvent(19, 19, &rig.plain()));
        require(vehicleFields.id == 19 && vehicleFields.word8 == 19, "EvNPCVehicle fields (+12 is not read)");
        const auto otherFields = retailWantedEventFields(RetailEvent(25));
        require(otherFields.id == 25, "a default id reads only getEventID");
    }
}

void strictStops(NpcRig &rig) {
    Manager m;
    const auto before = m.state.manager();
    const auto unchanged = [&](const std::string &what) {
        require(sameManager(m.state.manager(), before) && m.host.calls.empty(), what + ": the manager is unchanged");
    };
    for (const int32_t id : {16, 19, 22}) {
        const auto e = thrown([&] { m.events.raise(RetailEvent(id)); });
        require(e.find("0x343141") != std::string::npos && e.find("RetailAiEvent") != std::string::npos,
                "event " + std::to_string(id) + " without a payload throws (got: " + e + ")");
        unchanged("payload-less event " + std::to_string(id));
    }
    auto e = thrown([&] { m.events.raise(RetailAiEvent(16, 18, nullptr)); });
    require(e.find("0x3431b6") != std::string::npos && e.find("NULL") != std::string::npos,
            "EvNPC with a NULL +12 throws (got: " + e + ")");
    unchanged("NULL EvNPC");
    e = thrown([&] { m.events.raise(RetailAiEvent(16, 18, &rig.plain())); });
    require(e.find("not a Character") != std::string::npos, "EvNPC of a plain LevelObject throws (got: " + e + ")");
    unchanged("LevelObject EvNPC");
    e = thrown([&] { m.events.raise(RetailAiEvent(16, 18, &rig.unloadedNpc())); });
    require(e.find("428") != std::string::npos, "EvNPC of an NPC before NPC::Load throws (got: " + e + ")");
    unchanged("unloaded NPC EvNPC");
}
} // namespace

int main() {
    try {
        NpcRig rig;
        originalScripts(rig);
        producers(rig);
        strictStops(rig);
        std::cout << "retail_wanted_events: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "retail_wanted_events failed: " << e.what() << "\n";
        return 1;
    }
}
