// OG-113: replays original AI controller executions (og113_gen.py over the
// retail AIManager/NPCController/Civ*/Cop*/Guard/VehicleController text) and
// compares every step's ordered callee trace and the controller, manager, NPC
// and vehicle state. The fixture holds numbers only.
#include "retail_ai.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
#include "retail_ai_original.inc"

enum Op : std::uint32_t {
    Attach, Detach, Raise, ProcessWantedLevel, Printf, GoToNextPoint, NpcWait, GoToLocation, AttackTarget,
    NpcClearOnAlert, NpcFreeze, NpcFlee, GoToIdle, GetOutOfVehicle, Show, GomAdd, GomRemove, CanSee, RandomPos,
    SpawnNpcInVehicle, VehicleWait, VehicleFreeze, DriveToLocation, VehicleFlee, VehicleClearOnAlert, StopSiren,
    SetDriver, SetCurrentWaypoint, SetRotation, Enable, Disable, RunToLocation, SetTarget, GoToVehicle
};

using Row = std::vector<std::uint32_t>;

std::uint32_t bits(float f)
{
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
float real(std::uint32_t u)
{
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

// Identity tokens: LevelObject pointers the AI only compares.
unsigned char tokens[4096];
RetailAiObject token(std::uint32_t id) { return id ? reinterpret_cast<RetailAiObject>(&tokens[id]) : nullptr; }
std::uint32_t tokenId(RetailAiObject p)
{
    return p ? static_cast<std::uint32_t>(reinterpret_cast<unsigned char *>(p) - tokens) : 0u;
}

struct Log {
    std::vector<Row> rows;
    void add(Row r) { rows.push_back(std::move(r)); }
};

void point(Row &r, const RetailAiPoint &p)
{
    for (float v : p)
        r.push_back(bits(v));
}

struct Fixture;

struct FakeNpc final : RetailAiNpc {
    Fixture &fx;
    std::uint32_t id = 0, flags = 0, movement = 0, lo4 = 0;
    std::int32_t category = 0, weapon = 0, scene = -1;
    bool enabled = true, cansee = false;
    RetailAiPoint pos{}, origin{};
    std::array<float, 4> r372{};
    RetailAiObject tgt = nullptr;
    explicit FakeNpc(Fixture &f) : fx(f) {}
    Log &log();
    RetailAiObject object() override { return token(id); }
    std::uint32_t &flags356() override { return flags; }
    std::int32_t category428() override { return category; }
    std::uint32_t flags4() override { return lo4; }
    std::uint32_t &movementFlags() override { return movement; }
    RetailAiObject target() override { return tgt; }
    RetailAiPoint searchOrigin() override { return origin; }
    std::array<float, 4> rotation372() override { return r372; }
    void goToNextPoint(bool b) override { log().add({GoToNextPoint, id, b ? 1u : 0u}); }
    void wait(std::int32_t d) override { log().add({NpcWait, id, std::uint32_t(d)}); }
    void goToLocation(const RetailAiPoint &p) override
    {
        Row r{GoToLocation, id};
        point(r, p);
        log().add(r);
    }
    void runToLocation(const RetailAiPoint &p) override
    {
        Row r{RunToLocation, id};
        point(r, p);
        log().add(r);
    }
    void setTarget(RetailAiObject t) override
    {
        log().add({SetTarget, id, tokenId(t)});
        tgt = t;
    }
    void attackTarget(RetailAiObject t) override { log().add({AttackTarget, id, tokenId(t)}); }
    void goToVehicle(RetailAiObject v, bool a, bool b, bool c, bool d) override
    {
        log().add({GoToVehicle, id, tokenId(v), a, b, c, d});
    }
    void clearOnAlert() override { log().add({NpcClearOnAlert, id}); }
    void freeze() override { log().add({NpcFreeze, id}); }
    void flee(const RetailAiPoint &p) override
    {
        Row r{NpcFlee, id};
        point(r, p);
        log().add(r);
    }
    void goToIdle() override { log().add({GoToIdle, id}); }
    bool canSeeLevelObject(RetailAiObject t, RetailAiPoint &p) override
    {
        Row r{CanSee, id, tokenId(t)};
        point(r, p);
        log().add(r);
        return cansee;
    }
    void setRotation(const std::array<float, 4> &q) override
    {
        log().add({SetRotation, id, bits(q[0]), bits(q[1]), bits(q[2]), bits(q[3])});
    }
    std::int32_t weaponType() override { return weapon; }
    RetailAiPoint position() override { return pos; }
    RetailAiPoint nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &p) override;
    bool isEnabled() override { return enabled; }
    void enable() override { log().add({Enable, id}); }
    void disable() override { log().add({Disable, id}); }
    bool sceneVisible() override { return scene == 1; }
    void show() override { log().add({Show, id}); }
    void getOutOfVehicle(bool a, bool b) override { log().add({GetOutOfVehicle, id, a, b}); }
};

struct FakeVehicle final : RetailAiVehicle {
    Fixture &fx;
    std::uint32_t id = 0, flags = 0, driverId = 0;
    std::int32_t kind = 0;
    bool looping = false;
    RetailAiPoint pos{};
    RetailAiObject tgt = nullptr;
    float u188 = 0, u780 = 0, speed = 0;
    const RetailNpcPath *followed = nullptr;
    explicit FakeVehicle(Fixture &f) : fx(f) {}
    Log &log();
    RetailAiObject object() override { return token(id); }
    std::int32_t kind240() override { return kind; }
    std::uint32_t &flags344() override { return flags; }
    RetailAiObject aiTarget() override { return tgt; }
    void setAiTarget(RetailAiObject t) override { tgt = t; }
    float unknown188() override { return u188; }
    float unknown780Value() override { return u780; }
    void setAiSpeed(float v) override { speed = v; }
    RetailAiNpc *driver() override;
    void setDriver(RetailAiNpc *n) override { log().add({SetDriver, id, n ? tokenId(n->object()) : 0u}); }
    RetailAiPoint position() override { return pos; }
    RetailAiPoint nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &p) override;
    const RetailNpcPath *pathToFollow() override { return followed; }
    void setCurrentWaypoint(std::int32_t i) override { log().add({SetCurrentWaypoint, id, std::uint32_t(i)}); }
    bool isLoopingOnPathToFollow() override { return looping; }
    void wait(std::int32_t d) override { log().add({VehicleWait, id, std::uint32_t(d)}); }
    void freeze() override { log().add({VehicleFreeze, id}); }
    void driveToLocation(const RetailAiPoint &p, bool b) override
    {
        Row r{DriveToLocation, id};
        point(r, p);
        r.push_back(b);
        log().add(r);
    }
    void flee(const RetailAiPoint &p) override
    {
        Row r{VehicleFlee, id};
        point(r, p);
        log().add(r);
    }
    void clearOnAlert() override { log().add({VehicleClearOnAlert, id}); }
    void stopSiren() override { log().add({StopSiren, id}); }
};

struct NoLoad final : RetailNpcPathLoadHost {
    void loadLevelObject(const RetailNpcPathSource &) override {}
};

struct Fixture final : RetailAiWorld, RetailAiEvents {
    Log log;
    RetailEventManager sender;
    std::map<std::uint32_t, std::unique_ptr<FakeNpc>> npcs;
    std::map<std::uint32_t, std::unique_ptr<FakeVehicle>> vehicles;
    std::map<std::uint32_t, RetailAiPoint> objects;
    std::map<std::uint32_t, std::unique_ptr<RetailNpcPath>> paths;
    std::map<const RetailEventReceiver *, std::uint32_t> receiverIds;
    std::uint32_t nextReceiver = 100;
    RetailAiManager *aiManager = nullptr;
    bool playerPresent = true;
    std::uint32_t flags240 = 0, playerVehicleId = 0, u312 = 0, u368 = 0, u372 = 0;
    RetailAiPoint playerPos{};
    std::int32_t wanted = 0;
    std::vector<std::int32_t> lrand;
    RetailAiPoint random{};
    std::vector<std::uint32_t> spawnPool;

    std::uint32_t receiverId(const RetailEventReceiver &r)
    {
        if (&r == aiManager)
            return 1;
        auto it = receiverIds.find(&r);
        if (it != receiverIds.end())
            return it->second;
        return receiverIds[&r] = nextReceiver++;
    }
    // RetailAiEvents
    void attach(std::int32_t e, RetailEventReceiver &r) override { log.add({Attach, std::uint32_t(e), receiverId(r)}); }
    void detach(std::int32_t e, RetailEventReceiver &r) override { log.add({Detach, std::uint32_t(e), receiverId(r)}); }
    void raise(const RetailAiEvent &e) override
    {
        if (e.eventId() == 21)
            log.add({Raise, 21u, tokenId(e.subject())});
        else if (e.eventId() == 22)
            log.add({Raise, 22u, std::uint32_t(e.value())});
        else
            throw std::logic_error("unexpected raised event");
    }
    RetailEventManager &manager() override { return sender; }
    // RetailAiWorld
    RetailAiObject player() override { return playerPresent ? token(10) : nullptr; }
    std::uint32_t playerFlags240() override
    {
        if (!playerPresent)
            throw std::logic_error("NULL player dereference");
        return flags240;
    }
    RetailAiObject playerVehicle() override
    {
        if (!playerPresent)
            throw std::logic_error("NULL player dereference");
        return token(playerVehicleId);
    }
    RetailAiPoint objectPosition(RetailAiObject o) override
    {
        const auto id = tokenId(o);
        if (id == 10 && playerPresent)
            return playerPos;
        auto it = objects.find(id);
        if (it == objects.end())
            throw std::logic_error("position of an unknown object");
        return it->second;
    }
    RetailAiObject playerUnknown312() override { return token(u312); }
    RetailAiObject playerUnknown368() override { return token(u368); }
    bool playerUnknown372() override { return u372 != 0; }
    std::int32_t &wantedLevel() override { return wanted; }
    void processWantedLevel() override { log.add({ProcessWantedLevel, std::uint32_t(wanted)}); }
    std::int32_t lrand48() override
    {
        if (lrand.empty())
            throw std::logic_error("lrand48 sequence exhausted");
        const auto v = lrand.front();
        lrand.erase(lrand.begin());
        return v;
    }
    RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &v, std::int32_t meta, std::int32_t flag) override
    {
        log.add({SpawnNpcInVehicle, tokenId(v.object()), std::uint32_t(meta), std::uint32_t(flag)});
        if (spawnPool.empty())
            throw std::logic_error("spawn pool exhausted");
        const auto id = spawnPool.front();
        spawnPool.erase(spawnPool.begin());
        return npcs.at(id).get();
    }
    void gomRemove(RetailAiNpc &n) override { log.add({GomRemove, tokenId(n.object())}); }
    void gomAdd(RetailAiNpc &n, std::int32_t k) override { log.add({GomAdd, tokenId(n.object()), std::uint32_t(k)}); }
    void invalidAiType(std::int32_t t) override { log.add({Printf, std::uint32_t(t)}); }
    RetailAiNpc *npc(RetailAiObject o) override
    {
        auto it = npcs.find(tokenId(o));
        return it == npcs.end() ? nullptr : it->second.get();
    }
    RetailAiVehicle *vehicle(RetailAiObject o) override
    {
        auto it = vehicles.find(tokenId(o));
        return it == vehicles.end() ? nullptr : it->second.get();
    }
};

Log &FakeNpc::log() { return fx.log; }
Log &FakeVehicle::log() { return fx.log; }
RetailAiPoint FakeNpc::nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &p)
{
    Row r{RandomPos, id + 1000, std::uint32_t(a), std::uint32_t(b)};
    point(r, p);
    fx.log.add(r);
    return fx.random;
}
RetailAiPoint FakeVehicle::nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &p)
{
    Row r{RandomPos, id + 1000, std::uint32_t(a), std::uint32_t(b)};
    point(r, p);
    fx.log.add(r);
    return fx.random;
}
RetailAiNpc *FakeVehicle::driver() { return driverId ? fx.npcs.at(driverId).get() : nullptr; }

struct Reader {
    const unsigned int *p;
    std::uint32_t u() { return *p++; }
    std::int32_t s() { return static_cast<std::int32_t>(*p++); }
    float f() { return real(*p++); }
    RetailAiPoint pt()
    {
        RetailAiPoint r;
        for (auto &v : r)
            v = f();
        return r;
    }
};

std::uint32_t typeOf(const RetailEventReceiver *c)
{
    if (dynamic_cast<const RetailCivPassiveController *>(c))
        return 1;
    if (dynamic_cast<const RetailCivAgressiveController *>(c))
        return 2;
    if (dynamic_cast<const RetailCopController *>(c))
        return 3;
    if (dynamic_cast<const RetailGuardController *>(c))
        return 4;
    if (dynamic_cast<const RetailCopVehicleController *>(c))
        return 6;
    if (dynamic_cast<const RetailVehicleController *>(c))
        return 5;
    return 0;
}

std::uint32_t tableOf(const RetailAiTransition *t)
{
    const RetailAiTransition *all[] = {&retail_ai::civPassive, &retail_ai::npcScripted, &retail_ai::civAgressive,
                                       &retail_ai::gangMember, &retail_ai::cop,        &retail_ai::swat,
                                       &retail_ai::civVehicle, &retail_ai::copVehicle, &retail_ai::guard,
                                       &retail_ai::scriptedVehicle};
    for (std::uint32_t i = 0; i < 10; ++i)
        if (all[i] == t)
            return i;
    return 99;
}

// Controller transition table identity (the controller keeps a reference).
struct TableProbe : RetailNpcController {
    static const RetailAiTransition *of(const RetailNpcController &c)
    {
        return &static_cast<const TableProbe &>(c).transition;
    }
};
struct VehicleTableProbe : RetailVehicleController {
    static const RetailAiTransition *of(const RetailVehicleController &c)
    {
        return &static_cast<const VehicleTableProbe &>(c).transition;
    }
};

std::vector<std::uint32_t> snapshot(Fixture &fx, RetailAiManager &m, const std::vector<std::uint32_t> &npcOrder,
                                    const std::vector<std::uint32_t> &vehicleOrder,
                                    const std::map<const RetailNpcPath *, std::uint32_t> &pathIds)
{
    std::vector<std::uint32_t> st{std::uint32_t(m.npcControllers().size()), std::uint32_t(m.vehicleControllers().size())};
    for (const auto &c : m.npcControllers()) {
        const auto type = typeOf(c.get());
        Row r{fx.receiverId(*c), type, c->stateValue(), tableOf(TableProbe::of(*c))};
        if (type == 3) {
            const auto &cop = static_cast<const RetailCopController &>(*c);
            r.push_back(cop.pursuitLevel());
            r.push_back(cop.attemptedArrest());
        } else {
            r.push_back(0);
            r.push_back(0);
        }
        r.push_back(0);
        st.insert(st.end(), r.begin(), r.end());
    }
    for (const auto &c : m.vehicleControllers()) {
        const auto type = typeOf(c.get());
        Row r{fx.receiverId(*c), type, c->stateValue(), tableOf(VehicleTableProbe::of(*c))};
        r.push_back(c->pathValue() ? pathIds.at(c->pathValue()) : 0u);
        r.push_back(std::uint32_t(c->waypointValue()));
        r.push_back(type == 6 ? std::uint32_t(static_cast<const RetailCopVehicleController &>(*c).pursuitLevel()) : 0u);
        st.insert(st.end(), r.begin(), r.end());
    }
    st.push_back(m.context().hasAttemptedArrest ? 1u : 0u);
    st.push_back(std::uint32_t(fx.wanted));
    for (auto id : npcOrder) {
        auto &n = *fx.npcs.at(id);
        st.push_back(n.flags);
        st.push_back(n.movement);
        st.push_back(tokenId(n.tgt));
    }
    for (auto id : vehicleOrder) {
        auto &v = *fx.vehicles.at(id);
        st.push_back(v.flags);
        st.push_back(tokenId(v.tgt));
        st.push_back(bits(v.speed));
    }
    return st;
}

std::string show(const Row &r)
{
    std::string s = "[";
    for (auto v : r)
        s += std::to_string(v) + " ";
    return s + "]";
}

int failures = 0;

void runCase(int index, Reader &rd)
{
    Fixture fx;
    NoLoad noLoad;
    fx.playerPresent = rd.u() != 0;
    fx.flags240 = rd.u();
    fx.playerPos = rd.pt();
    fx.playerVehicleId = rd.u();
    fx.u312 = rd.u();
    fx.u368 = rd.u();
    fx.u372 = rd.u();
    fx.wanted = rd.s();
    const bool arrest = rd.u() != 0;
    for (auto n = rd.u(); n; --n)
        fx.lrand.push_back(rd.s());
    fx.random = rd.pt();
    for (auto n = rd.u(); n; --n) {
        const auto id = rd.u();
        fx.objects[id] = rd.pt();
    }
    std::map<const RetailNpcPath *, std::uint32_t> pathIds;
    for (auto n = rd.u(); n; --n) {
        const auto id = rd.u();
        RetailNpcPathSource src{id, {}};
        for (auto k = rd.u() * 3; k; --k)
            src.scalarCoordinates.push_back(rd.s());
        fx.paths[id] = std::make_unique<RetailNpcPath>(std::move(src), noLoad);
        pathIds[fx.paths[id].get()] = id;
    }
    std::vector<std::uint32_t> npcOrder, vehicleOrder;
    for (auto n = rd.u(); n; --n) {
        auto npc = std::make_unique<FakeNpc>(fx);
        npc->id = rd.u();
        npc->category = rd.s();
        npc->flags = rd.u();
        npc->lo4 = rd.u();
        npc->weapon = rd.s();
        npc->pos = rd.pt();
        npc->scene = rd.s();
        npc->enabled = rd.u() != 0;
        npc->cansee = rd.u() != 0;
        npc->origin = rd.pt();
        for (auto &v : npc->r372)
            v = rd.f();
        npc->movement = rd.u();
        npcOrder.push_back(npc->id);
        if (npc->id >= 8)
            fx.spawnPool.push_back(npc->id);
        fx.npcs[npc->id] = std::move(npc);
    }
    for (auto n = rd.u(); n; --n) {
        auto v = std::make_unique<FakeVehicle>(fx);
        v->id = rd.u();
        v->kind = rd.s();
        v->flags = rd.u();
        v->pos = rd.pt();
        v->tgt = token(rd.u());
        v->u188 = rd.f();
        v->u780 = rd.f();
        v->driverId = rd.u();
        const auto path = rd.u();
        v->followed = path ? fx.paths.at(path).get() : nullptr;
        v->looping = rd.u() != 0;
        vehicleOrder.push_back(v->id);
        fx.vehicles[v->id] = std::move(v);
    }
    // The player's vehicle and the extra identities are LevelObjects with a position.
    std::vector<Row> steps;
    for (auto n = rd.u(); n; --n) {
        Row s;
        for (int k = 0; k < 5; ++k)
            s.push_back(rd.u());
        steps.push_back(s);
    }
    fx.log.rows.clear();
    RetailAiManager manager(fx, fx);
    fx.aiManager = &manager;
    fx.receiverIds.clear();
    fx.nextReceiver = 100;
    manager.context().hasAttemptedArrest = arrest;
    // The constructor's four attaches precede every case in the original too
    // (the oracle clears its trace after AIManager()).
    fx.log.rows.clear();
    for (std::size_t si = 0; si < steps.size(); ++si) {
        const auto &s = steps[si];
        fx.log.rows.clear();
        try {
            switch (s[0]) {
            case 1:
                manager.addAI(*fx.npcs.at(s[1]), s[2]);
                break;
            case 2:
                manager.addAI(*fx.vehicles.at(s[1]), s[2]);
                break;
            case 3:
                manager.removeAI(*fx.npcs.at(s[1]));
                break;
            case 4:
                manager.removeAI(*fx.vehicles.at(s[1]));
                break;
            case 5:
                manager.clean();
                break;
            case 6: {
                RetailEventReceiver *receiver = nullptr;
                if (s[1] == 1)
                    receiver = &manager;
                for (auto &[r, id] : fx.receiverIds)
                    if (id == s[1])
                        receiver = const_cast<RetailEventReceiver *>(r);
                if (!receiver)
                    throw std::logic_error("no receiver " + std::to_string(s[1]));
                const auto eid = std::int32_t(s[2]);
                const bool targetEvent = eid == 17 || eid == 18 || eid == 20 || eid == 21;
                RetailAiEvent e(eid, targetEvent ? 0 : std::int32_t(s[3]), token(s[4]));
                receiver->onEvent(e, fx.sender);
                break;
            }
            }
        } catch (const std::exception &e) {
            std::printf("case %d step %zu threw: %s\n", index, si, e.what());
            ++failures;
            return;
        }
        // Expected trace and state.
        const auto rows = rd.u();
        std::vector<Row> expected;
        for (std::uint32_t r = 0; r < rows; ++r) {
            Row row{rd.u()};
            for (auto k = rd.u(); k; --k)
                row.push_back(rd.u());
            expected.push_back(row);
        }
        Row expectedState;
        for (auto k = rd.u(); k; --k)
            expectedState.push_back(rd.u());
        const auto state = snapshot(fx, manager, npcOrder, vehicleOrder, pathIds);
        if (expected != fx.log.rows || expectedState != state) {
            ++failures;
            if (failures < 20) {
                std::printf("case %d step %zu mismatch\n", index, si);
                const auto n = std::max(expected.size(), fx.log.rows.size());
                for (std::size_t i = 0; i < n; ++i)
                    std::printf("  exp %s  got %s\n", i < expected.size() ? show(expected[i]).c_str() : "-",
                                i < fx.log.rows.size() ? show(fx.log.rows[i]).c_str() : "-");
                std::printf("  state exp %s\n  state got %s\n", show(expectedState).c_str(), show(state).c_str());
            }
            return;
        }
    }
    fx.aiManager = nullptr;
}
// ---- NPC::clearOnAlert / attackTarget(LevelObject*) / triggerCombatSFX replay.
#include "retail_ai_npc_ops_original.inc"

struct OpsLog {
    std::vector<Row> rows;
};

struct FakeCore final : RetailAiNpcCore {
    OpsLog &log;
    std::uint32_t flags = 0, acquired = 0;
    RetailAiObject tgt = nullptr;
    std::uint8_t state452 = 7;
    explicit FakeCore(OpsLog &l) : log(l) {}
    void setCoreTarget(RetailAiObject o) override
    {
        log.rows.push_back({1, 2, tokenId(o)});
        tgt = o;
    }
    RetailAiObject coreTarget() override { return tgt; }
    std::uint32_t &coreFlags356() override { return flags; }
    void setAttackState452(bool v) override { state452 = v ? 1 : 0; }
    void equipWeapon(bool a, bool b) override { log.rows.push_back({3, 2, a, b}); }
    void acquireTarget() override
    {
        log.rows.push_back({4, 2});
        if (acquired)
            tgt = token(acquired);
    }
    void raiseNpcEvent(std::int32_t state) override { log.rows.push_back({2, 16, std::uint32_t(state), 2}); }
};

struct FakeCombatNpc final : RetailAiCombatNpc {
    std::uint32_t flags = 0;
    std::uint8_t state452 = 7;
    std::uint32_t combatFlags356() override { return flags; }
    void setCombatAttackState452(bool v) override { state452 = v ? 1 : 0; }
};

struct FakeSfx final : RetailAiCombatSfxHost {
    OpsLog &log;
    std::uint32_t now = 0;
    std::vector<std::int32_t> draws;
    std::vector<FakeCombatNpc> objects{4};
    std::vector<std::uint32_t> categories{5, 5, 3, 5};
    explicit FakeSfx(OpsLog &l) : log(l)
    {
        objects[0].flags = 0x40;
        objects[2].flags = 0x40;
        objects[3].flags = 0x41;
    }
    std::uint32_t realTime() override { return now; }
    std::int32_t sfxRand48() override
    {
        if (draws.empty())
            throw std::logic_error("lrand48 sequence exhausted");
        const auto v = draws.front();
        draws.erase(draws.begin());
        return v;
    }
    // playEx(id, 0, false, 1.0f, 0, true, 1.0f, 0) with SoundManager::unknown140 set.
    void playSound(std::int32_t id) override
    {
        log.rows.push_back({5, std::uint32_t(id), 0, 0, bits(1.0f), 0, 1, bits(1.0f), 0, 1});
    }
    std::vector<RetailAiCombatNpc *> category5Objects() override
    {
        std::vector<RetailAiCombatNpc *> out;
        for (std::size_t i = 0; i < objects.size(); ++i)
            if (categories[i] == 5)
                out.push_back(&objects[i]);
        return out;
    }
};

// NPC::_detect scenario (og113_npcops.py 'detect'): NPC 2 at (100, 200, 0)
// with radius² 1e6, target 3 (NPC / riding NPC / vehicle) or the Player 10,
// vehicle 5 one unit beside the target.
struct FakeDetect final : RetailAiDetectNpc, RetailAiDetectHost {
    OpsLog &log;
    std::uint32_t flags = 0, playerFlags = 0;
    std::int32_t category = 0;
    bool cinematic = false, seen = false, targetScene = true, riding = false;
    std::uint32_t target = 0, kind = 0;
    RetailAiPoint npcPos{100, 200, 0}, targetPos{}, facing{0, 2, 0};
    explicit FakeDetect(OpsLog &l) : log(l) {}
    std::uint32_t &detectFlags356() override { return flags; }
    RetailAiObject detectTarget() override { return token(target); }
    void storeDetectTarget(RetailAiObject o) override { target = tokenId(o); }
    bool hasSceneNode() override { return true; }
    float searchRadiusSquared() override { return 1000000.0f; }
    std::int32_t detectCategory428() override { return category; }
    RetailAiPoint detectPosition() override { return npcPos; }
    RetailAiPoint front() override { return facing; }
    bool detectCanSee(RetailAiObject o, RetailAiPoint &p) override
    {
        log.rows.push_back({6, 2, tokenId(o), bits(p[0]), bits(p[1]), bits(p[2])});
        return seen;
    }
    void arrest() override { log.rows.push_back({7, 2}); }
    void raiseDetectEvent(std::int32_t state) override { log.rows.push_back({2, 16, std::uint32_t(state), 2}); }
    bool inCinematic() override { return cinematic; }
    bool objectHasSceneNode(RetailAiObject o) override { return tokenId(o) == 5 || targetScene; }
    std::int32_t objectCategory(RetailAiObject o) override
    {
        const auto id = tokenId(o);
        return id == 5 ? 3 : (kind == 5 ? 3 : 5);
    }
    std::uint32_t objectMovementFlags(RetailAiObject o) override
    {
        return tokenId(o) == 10 ? playerFlags : (riding ? 0x400u : 0u);
    }
    RetailAiObject objectVehicle(RetailAiObject o) override { return tokenId(o) == 3 && riding ? token(5) : nullptr; }
    RetailAiPoint objectPosition(RetailAiObject o) override
    {
        if (tokenId(o) == 5)
            return {targetPos[0] + 1.0f, targetPos[1], targetPos[2]};
        return targetPos;
    }
    RetailAiObject detectPlayer() override { return kind == 4 ? token(10) : nullptr; }
    std::uint32_t detectPlayerFlags240() override { return playerFlags; }
};

int runNpcOps()
{
    const unsigned int *p = retailAiNpcOpsOriginal;
    const unsigned int cases = *p++;
    int bad = 0;
    for (unsigned int i = 0; i < cases; ++i) {
        const unsigned int length = *p++;
        Reader rd{p};
        p += length;
        const auto kind = rd.u();
        std::uint32_t a[7] = {};
        for (int k = 0; k < (kind == 4 ? 7 : 6); ++k)
            a[k] = rd.u();
        std::vector<Row> expected;
        for (auto n = rd.u(); n; --n) {
            Row r;
            for (auto k = rd.u(); k; --k)
                r.push_back(rd.u());
            expected.push_back(r);
        }
        Row expectedState;
        for (auto n = rd.u(); n; --n)
            expectedState.push_back(rd.u());
        OpsLog log;
        Row state;
        if (kind == 4) {
            // cin, kind (none, noscene, npc, riding, player, vehicle), flags, where, seen, cat, playerFlag
            FakeDetect d(log);
            d.cinematic = a[0] != 0;
            d.kind = a[1];
            d.flags = a[2];
            const RetailAiPoint offsets[] = {{30, 40, 0}, {0, 600, 10}, {0, -600, 0}, {5000, 0, 0}, {100, 120, 30}, {0, 0, 0}};
            for (int k = 0; k < 3; ++k)
                d.targetPos[k] = d.npcPos[k] + offsets[a[3]][k];
            if (a[3] == 5)
                d.facing = {0, 0, 0};
            d.seen = a[4] != 0;
            d.category = std::int32_t(a[5]);
            d.playerFlags = a[6];
            d.target = a[1] == 0 ? 0u : (a[1] == 4 ? 10u : 3u);
            d.targetScene = a[1] != 1;
            d.riding = a[1] == 3;
            retailNpcDetect(d, d);
            state = {d.flags, d.target};
        } else if (kind == 1 || kind == 2) {
            FakeCore core(log);
            core.flags = a[0];
            core.tgt = token(a[1]);
            core.acquired = a[3];
            if (kind == 1)
                retailNpcClearOnAlert(core);
            else
                retailNpcAttackTarget(core, token(a[2]));
            state = {core.flags, tokenId(core.tgt), core.state452};
        } else {
            FakeSfx sfx(log);
            RetailAiGlobals globals;
            sfx.now = a[1];
            globals.combatSfxTimer = std::int32_t(a[2]);
            sfx.draws = {std::int32_t(a[3]), std::int32_t(a[4])};
            retailNpcTriggerCombatSFX(globals, sfx, std::int32_t(a[0]));
            state = {std::uint32_t(globals.combatSfxTimer), std::uint32_t(sfx.draws.size())};
            for (auto &o : sfx.objects)
                state.push_back(o.state452);
        }
        if (log.rows != expected || state != expectedState) {
            if (++bad < 10)
                std::printf("npc op case %u (kind %u) mismatch: state exp %s got %s\n", i, kind,
                            show(expectedState).c_str(), show(state).c_str());
        }
    }
    std::printf("retail_ai: %u original NPC operation cases, %d failures\n", cases, bad);
    return bad;
}

// NPC::_detect 0x2ff181 at its limits, for an NPC that looks along +Y and has a search radius of 1000. It notices a target that
// it can see at most 1.5 rad beside its view (0x2ff48a, literal 0x3fc00000) or at most a quarter of the radius away (0x2ff49a,
// 0.0625 of the square), and arrests the marked Player at most 200 cm away (0x2ff506, literal 40000).
int detectLimits()
{
    int bad = 0;
    const auto rows = [](RetailAiPoint offset, std::uint32_t kind) {
        OpsLog log;
        FakeDetect d(log);
        d.kind = kind;
        d.target = kind == 4 ? 10u : 3u;
        d.playerFlags = kind == 4 ? 0x80000000u : 0u;
        d.seen = true;
        for (std::size_t k = 0; k < 3; ++k)
            d.targetPos[k] = d.npcPos[k] + offset[k];
        retailNpcDetect(d, d);
        return log.rows;
    };
    const auto check = [&](const char *what, bool result, bool expected) {
        if (result != expected) {
            ++bad;
            std::printf("NPC::_detect limit: %s\n", what);
        }
    };
    const auto noticed = [&](RetailAiPoint offset) {
        for (const Row &row : rows(offset, 2))
            if (row == Row{2, 16, 18, 2})
                return true;
        return false;
    };
    const auto arrested = [&](RetailAiPoint offset) {
        for (const Row &row : rows(offset, 4))
            if (row == Row{7, 2})
                return true;
        return false;
    };
    const auto beside = [](double angle) { // 500 cm away
        return RetailAiPoint{static_cast<float>(500 * std::sin(angle)), static_cast<float>(500 * std::cos(angle)), 0};
    };
    check("1.49 rad beside the view", noticed(beside(1.49)), true);
    check("1.51 rad beside the view", noticed(beside(1.51)), false);
    check("250 cm behind", noticed({0, -250, 0}), true);
    check("251 cm behind", noticed({0, -251, 0}), false);
    check("the Player at 200 cm", arrested({0, 200, 0}), true);
    check("the Player at 201 cm", arrested({0, 201, 0}), false);
    return bad;
}

// ---- OG-533: CivAgressiveController and GuardController paths, written from the arm1136jf-s text of
// libsanangeles.so (build/reviews/OG-533/arm): CivAgressiveController onEvent 0x34084d, switchState 0x3408a9,
// ctor 0x340985, D2 0x340945; GuardController onEvent 0x341f31, switchState 0x3420cd (jump table 0x431814:
// 1 0x3421aa, 2 0x3421da, 3 0x3420ec, 8 0x3421cc, 10 0x342146, else 0x34213c), ctor 0x342221, D2 0x341d25;
// NPCController::onEvent 0x34228d. The expected rows are the original call sequences, so a mutated branch, table
// row or argument fails a named check. Ids: NPC 2, Player 10, the Player's car 5, another LevelObject 7.
int og533Bad = 0, og533Checks = 0;

void og533Expect(const char *what, const std::vector<Row> &got, const std::vector<Row> &want)
{
    ++og533Checks;
    if (got == want)
        return;
    ++og533Bad;
    std::printf("OG-533 %s: call trace mismatch\n", what);
    const auto n = std::max(got.size(), want.size());
    for (std::size_t i = 0; i < n; ++i)
        std::printf("  exp %s  got %s\n", i < want.size() ? show(want[i]).c_str() : "-",
                    i < got.size() ? show(got[i]).c_str() : "-");
}

void og533Check(const char *what, bool ok)
{
    ++og533Checks;
    if (ok)
        return;
    ++og533Bad;
    std::printf("OG-533 %s: failed\n", what);
}

// Each check builds its scene on the heap (std::make_unique): a Debug build gives every scene of a check function its
// own frame slot, and the scenes together overflow the 1 MB main-thread stack.
struct Og533Scene {
    Fixture fx;
    RetailAiManager manager{fx, fx};
    FakeNpc *npc = nullptr;
    explicit Og533Scene(std::int32_t category, std::uint32_t flags = 0)
    {
        fx.aiManager = &manager;
        fx.receiverIds.clear(); // AIManager()'s attaches ran before the manager's id 1 was known (as runCase)
        fx.nextReceiver = 100;
        auto n = std::make_unique<FakeNpc>(fx);
        n->id = 2;
        n->category = category;
        n->flags = flags;
        n->pos = {100, 200, 0};
        n->origin = {-300, 40, 5};
        n->r372 = {0.5f, 0.5f, 0.5f, 0.5f};
        n->weapon = 1;
        npc = n.get();
        fx.npcs[2] = std::move(n);
        fx.playerPos = {1000, 2000, 30};
        fx.playerVehicleId = 5;
        fx.objects[5] = {1100, 2100, 40};
        fx.objects[7] = {-50, -60, 0};
        fx.log.rows.clear();
    }
    ~Og533Scene() { fx.aiManager = nullptr; }
    RetailNpcController &controller() { return *manager.npcControllers().front(); }
    std::vector<Row> add(std::uint32_t initial)
    {
        fx.log.rows.clear();
        manager.addAI(*npc, initial);
        return fx.log.rows;
    }
    std::vector<Row> evnpc(std::uint32_t condition, std::uint32_t subject = 2)
    {
        fx.log.rows.clear();
        controller().onEvent(RetailAiEvent(16, std::int32_t(condition), token(subject)), fx.sender);
        return fx.log.rows;
    }
    // EvPlayer 22 (PlayerTest state +8); the 12-byte event has no +12 word (the harness passes NULL).
    std::vector<Row> player(std::int32_t state)
    {
        fx.log.rows.clear();
        controller().onEvent(RetailAiEvent(22, state, nullptr), fx.sender);
        return fx.log.rows;
    }
    std::uint32_t state() { return controller().stateValue(); }
};

void og533CivAgressive()
{
    // AIManager::addAI 0x340455: +428 1 and 2 build CivAgressiveController (state 0 becomes 1). The ctor runs
    // goToNextPoint(false) for state 1 before both attaches (0x3409a6 beq 0x3409cc), and nothing for other states.
    for (std::int32_t category : {1, 2}) {
        auto scene = std::make_unique<Og533Scene>(category);
        Og533Scene &s = *scene;
        og533Expect("CivAgressive ctor state 1", s.add(0),
                    {{GoToNextPoint, 2, 0}, {Attach, 16, 100}, {Attach, 22, 100}});
        og533Check("CivAgressive ctor state 1 stored", s.state() == 1);
        og533Check("CivAgressive table", TableProbe::of(s.controller()) == &retail_ai::civAgressive);
    }
    {
        auto scene = std::make_unique<Og533Scene>(2);
        Og533Scene &s = *scene;
        og533Expect("CivAgressive ctor state 8", s.add(8), {{Attach, 16, 100}, {Attach, 22, 100}});
        og533Check("CivAgressive ctor state 8 stored", s.state() == 8);
        s.fx.log.rows.clear();
        s.manager.removeAI(*s.npc);
        og533Expect("CivAgressive D2", s.fx.log.rows, {{Detach, 16, 100}, {Detach, 22, 100}});
    }
    // The 8 -> 6 -> 2 -> 1 cycle over the retail table (rows 1,8,6; 6,1,8; 8,13,1; 1,6,2; 2,5,1; ...).
    {
        auto scene = std::make_unique<Og533Scene>(2);
        Og533Scene &s = *scene;
        s.npc->tgt = token(7);
        s.add(0);
        og533Expect("CivAgressive 1 -8-> 6 attacks the Player", s.evnpc(8), {{AttackTarget, 2, 10}});
        og533Check("CivAgressive state 6", s.state() == 6);
        og533Expect("CivAgressive 6 -21-> 6", s.evnpc(21), {{AttackTarget, 2, 10}});
        og533Check("CivAgressive state 6 kept", s.state() == 6);
        og533Expect("CivAgressive 6 -1-> 8 attacks +260", s.evnpc(1), {{AttackTarget, 2, 7}});
        og533Check("CivAgressive state 8", s.state() == 8);
        for (std::uint32_t c : {11u, 12u, 21u})
            og533Expect("CivAgressive 8 -11/12/21-> 8", s.evnpc(c), {{AttackTarget, 2, 7}});
        og533Expect("CivAgressive 8 -8-> no row", s.evnpc(8), {});
        og533Expect("CivAgressive 8 -6-> no row", s.evnpc(6), {});
        og533Check("CivAgressive state 8 after no row", s.state() == 8);
        og533Expect("CivAgressive EvNPC of another NPC", s.evnpc(13, 3), {});
        og533Expect("CivAgressive EvPlayer 13 is no EvNPC", s.player(13), {});
        og533Check("CivAgressive state 8 kept", s.state() == 8);
        og533Expect("CivAgressive 8 -13-> 1 goToNextPoint(false)", s.evnpc(13), {{GoToNextPoint, 2, 0}});
        og533Check("CivAgressive state 1", s.state() == 1);
        og533Expect("CivAgressive 1 -6-> 2 wait(2)", s.evnpc(6), {{NpcWait, 2, 2}});
        og533Check("CivAgressive state 2", s.state() == 2);
        og533Expect("CivAgressive 2 -9-> no row", s.evnpc(9), {});
        og533Expect("CivAgressive 2 -5-> 1", s.evnpc(5), {{GoToNextPoint, 2, 0}});
        og533Expect("CivAgressive 1 -7-> 2", s.evnpc(7), {{NpcWait, 2, 2}});
        og533Expect("CivAgressive 2 -5-> 1 again", s.evnpc(5), {{GoToNextPoint, 2, 0}});
        og533Expect("CivAgressive 1 -1-> 1", s.evnpc(1), {{GoToNextPoint, 2, 0}});
        og533Expect("CivAgressive 1 -9-> 8", s.evnpc(9), {{AttackTarget, 2, 7}});
        og533Expect("CivAgressive 8 -13-> 1 once more", s.evnpc(13), {{GoToNextPoint, 2, 0}});
        og533Expect("CivAgressive 1 -21-> 8", s.evnpc(21), {{AttackTarget, 2, 7}});
        og533Check("CivAgressive state 8 at the end", s.state() == 8);
    }
    // State 9 (an addAI initial state; its only row is 9,22,8) and a state without a switchState case (4).
    {
        auto scene = std::make_unique<Og533Scene>(1);
        Og533Scene &s = *scene;
        s.npc->tgt = token(7);
        s.add(9);
        og533Expect("CivAgressive 9 -22-> 8", s.evnpc(22), {{AttackTarget, 2, 7}});
        og533Check("CivAgressive 9 -22-> state 8", s.state() == 8);
    }
    {
        auto scene = std::make_unique<Og533Scene>(1);
        Og533Scene &s = *scene;
        og533Expect("CivAgressive ctor state 4", s.add(4), {{Attach, 16, 100}, {Attach, 22, 100}});
        for (std::uint32_t c : {1u, 5u, 6u, 9u, 21u})
            og533Expect("CivAgressive state 4 has no row", s.evnpc(c), {});
        og533Check("CivAgressive state 4 kept", s.state() == 4);
    }
    // switchState(6) without a Player: GetPlayer() NULL gives attackTarget(NULL) (0x3408e4 beq 0x3408fa).
    {
        auto scene = std::make_unique<Og533Scene>(2);
        Og533Scene &s = *scene;
        s.add(0);
        s.fx.playerPresent = false;
        og533Expect("CivAgressive switchState(6) without a Player", s.evnpc(8), {{AttackTarget, 2, 0}});
    }
    // EvPlayer 22: 9 (the Player got into a car) SetTarget(GetPlayer()->getVehicle()) through vt+0xdc; 10 (got out)
    // SetTarget(the Player, NULL without one). Neither tests the state (unlike CivPassiveController's state 8).
    for (std::uint32_t initial : {1u, 2u, 6u, 8u}) {
        auto scene = std::make_unique<Og533Scene>(2);
        Og533Scene &s = *scene;
        s.npc->tgt = token(7);
        s.add(initial);
        const auto before = s.state();
        og533Expect("CivAgressive EvPlayer 9 targets the car", s.player(9), {{SetTarget, 2, 5}});
        og533Check("CivAgressive EvPlayer 9 keeps the state", s.state() == before);
        og533Expect("CivAgressive EvPlayer 10 targets the Player", s.player(10), {{SetTarget, 2, 10}});
        og533Check("CivAgressive EvPlayer 10 keeps the state", s.state() == before);
        for (std::int32_t other : {0, 1, 2, 4, 8, 11, 22})
            og533Expect("CivAgressive EvPlayer other", s.player(other), {});
    }
    // The car entry / exit then the attack: state 8 re-attacks its +260 on 21, so the target follows the Player.
    {
        auto scene = std::make_unique<Og533Scene>(2);
        Og533Scene &s = *scene;
        s.add(0);
        s.evnpc(9);
        og533Expect("CivAgressive EvPlayer 9 in state 8", s.player(9), {{SetTarget, 2, 5}});
        og533Expect("CivAgressive 8 -21-> 8 attacks the car", s.evnpc(21), {{AttackTarget, 2, 5}});
        og533Expect("CivAgressive EvPlayer 10 in state 8", s.player(10), {{SetTarget, 2, 10}});
        og533Expect("CivAgressive 8 -21-> 8 attacks the Player", s.evnpc(21), {{AttackTarget, 2, 10}});
    }
    {
        auto scene = std::make_unique<Og533Scene>(2);
        Og533Scene &s = *scene;
        s.add(0);
        s.fx.playerVehicleId = 0;
        og533Expect("CivAgressive EvPlayer 9 with no car", s.player(9), {{SetTarget, 2, 0}});
        s.fx.playerPresent = false;
        og533Expect("CivAgressive EvPlayer 10 without a Player", s.player(10), {{SetTarget, 2, 0}});
        // EvPlayer 9 calls GetPlayer()->getVehicle() with no NULL test (0x340892..0x34089a): the fixture's NULL
        // player dereference.
        bool threw = false;
        try {
            s.player(9);
        } catch (const std::logic_error &) {
            threw = true;
        }
        og533Check("CivAgressive EvPlayer 9 reads getVehicle of the Player", threw);
    }
}

void og533Guard()
{
    // ctor 0x342221: NPCController(state), +356 &= ~0x40000, attach 16 and 22, switchState(3, 19): clearOnAlert,
    // Character::goToIdle, SetTarget(the riding target), +356 |= 0x80. State 3 whatever addAI passed.
    for (std::uint32_t initial : {0u, 8u, 1u}) {
        auto scene = std::make_unique<Og533Scene>(5, 0x40040u);
        Og533Scene &s = *scene;
        og533Expect("Guard ctor", s.add(initial),
                    {{Attach, 16, 100}, {Attach, 22, 100}, {NpcClearOnAlert, 2}, {GoToIdle, 2}, {SetTarget, 2, 10}});
        og533Check("Guard ctor state 3", s.state() == 3);
        og533Check("Guard ctor flags", s.npc->flags == 0xc0u);
        og533Check("Guard table", TableProbe::of(s.controller()) == &retail_ai::guard);
    }
    {
        auto scene = std::make_unique<Og533Scene>(5);
        Og533Scene &s = *scene;
        s.fx.flags240 = 0x400;
        og533Expect("Guard ctor riding", s.add(0),
                    {{Attach, 16, 100}, {Attach, 22, 100}, {NpcClearOnAlert, 2}, {GoToIdle, 2}, {SetTarget, 2, 5}});
        s.fx.log.rows.clear();
        s.manager.removeAI(*s.npc);
        og533Expect("Guard D2", s.fx.log.rows, {{Detach, 16, 100}, {Detach, 22, 100}});
    }
    {
        auto scene = std::make_unique<Og533Scene>(5);
        Og533Scene &s = *scene;
        s.fx.flags240 = 0x400;
        s.fx.playerVehicleId = 0; // the seat bit without a vehicle: the Player
        og533Expect("Guard ctor seat bit without a car", s.add(0),
                    {{Attach, 16, 100}, {Attach, 22, 100}, {NpcClearOnAlert, 2}, {GoToIdle, 2}, {SetTarget, 2, 10}});
    }
    // The give-up cycle: 3 -18-> 8 -19-> 10 -1-> 2 -5-> 1 -1-> 3.
    {
        auto scene = std::make_unique<Og533Scene>(5, 0x10040u);
        Og533Scene &s = *scene;
        s.add(0);
        og533Expect("Guard 3 -18-> 8", s.evnpc(18), {{AttackTarget, 2, 10}});
        og533Check("Guard state 8", s.state() == 8);
        og533Expect("Guard 8 -19-> 10 runs to the Player", s.evnpc(19), {{RunToLocation, 2, bits(1000), bits(2000), bits(30)}});
        og533Check("Guard state 10 clears 0x40", s.state() == 10 && (s.npc->flags & 0x40u) == 0);
        og533Expect("Guard 10 -1-> 2 wait(5)", s.evnpc(1), {{NpcWait, 2, 5}});
        og533Check("Guard state 2", s.state() == 2);
        og533Check("Guard 0x10000 before state 1", (s.npc->flags & 0x10000u) != 0);
        og533Expect("Guard 2 -5-> 1 runs to +360", s.evnpc(5), {{RunToLocation, 2, bits(-300), bits(40), bits(5)}});
        og533Check("Guard state 1", s.state() == 1);
        // EvNPC 5 in state 1 (tested after NPCController::onEvent's transition) clears 0x10000; state 1 sets 0x80000.
        og533Check("Guard state 1 flags", (s.npc->flags & 0x10000u) == 0 && (s.npc->flags & 0x80000u) != 0);
        // EvNPC 1: the 1 -> 3 row runs first, so the state == 1 test (SetRotation(+372), clear 0x80000) never passes.
        og533Expect("Guard 1 -1-> 3", s.evnpc(1), {{NpcClearOnAlert, 2}, {GoToIdle, 2}, {SetTarget, 2, 10}});
        og533Check("Guard state 3 again", s.state() == 3);
        og533Check("Guard 0x80000 kept", (s.npc->flags & 0x80000u) != 0);
    }
    // The other rows: 8 -26-> 2, 8 -11-> 1, and 9 / 18 to 8 from 3, 10, 2 and 1.
    {
        auto scene = std::make_unique<Og533Scene>(5);
        Og533Scene &s = *scene;
        s.add(0);
        s.evnpc(9);
        og533Expect("Guard 8 -26-> 2", s.evnpc(26), {{NpcWait, 2, 5}});
        og533Expect("Guard 2 -9-> 8", s.evnpc(9), {{AttackTarget, 2, 10}});
        og533Expect("Guard 8 -11-> 1", s.evnpc(11), {{RunToLocation, 2, bits(-300), bits(40), bits(5)}});
        og533Expect("Guard 1 -9-> 8", s.evnpc(9), {{AttackTarget, 2, 10}});
        s.evnpc(26);
        og533Expect("Guard 2 -18-> 8", s.evnpc(18), {{AttackTarget, 2, 10}});
        s.evnpc(11);
        og533Expect("Guard 1 -18-> 8", s.evnpc(18), {{AttackTarget, 2, 10}});
        s.evnpc(19);
        og533Expect("Guard 10 -9-> 8", s.evnpc(9), {{AttackTarget, 2, 10}});
        s.evnpc(19);
        og533Expect("Guard 10 -18-> 8", s.evnpc(18), {{AttackTarget, 2, 10}});
        og533Expect("Guard 8 -18-> no row", s.evnpc(18), {});
        og533Check("Guard state 8 kept", s.state() == 8);
    }
    // State 10: getWeapon()->getWeaponType() 8 skips the run (0x342164); a riding Player is run to at the car.
    {
        auto scene = std::make_unique<Og533Scene>(5, 0x40u);
        Og533Scene &s = *scene;
        s.npc->weapon = 8;
        s.add(0);
        s.evnpc(18);
        og533Expect("Guard state 10 with weapon type 8", s.evnpc(19), {});
        og533Check("Guard state 10 weapon 8 still clears 0x40", s.state() == 10 && (s.npc->flags & 0x40u) == 0);
    }
    {
        auto scene = std::make_unique<Og533Scene>(5);
        Og533Scene &s = *scene;
        s.add(0);
        s.evnpc(18);
        s.fx.flags240 = 0x400;
        og533Expect("Guard state 10 riding", s.evnpc(19), {{RunToLocation, 2, bits(1100), bits(2100), bits(40)}});
    }
    // EvNPC 21 (any state): SetTarget(the riding target); EvNPC 5 outside state 1 keeps 0x10000.
    {
        auto scene = std::make_unique<Og533Scene>(5, 0x10000u);
        Og533Scene &s = *scene;
        s.add(0);
        og533Expect("Guard EvNPC 21", s.evnpc(21), {{SetTarget, 2, 10}});
        s.fx.flags240 = 0x400;
        og533Expect("Guard EvNPC 21 riding", s.evnpc(21), {{SetTarget, 2, 5}});
        og533Expect("Guard EvNPC 5 in state 3", s.evnpc(5), {});
        og533Check("Guard EvNPC 5 in state 3 keeps 0x10000", (s.npc->flags & 0x10000u) != 0);
        og533Expect("Guard EvNPC 21 of another NPC", s.evnpc(21, 3), {});
    }
    // EvPlayer 22 9 / 10: canSeeLevelObject(the Player's car, (0, 0, 0)); seen: SetTarget(car / Player), +356 |= 0x80;
    // not seen: SetTarget, +356 |= 0x180, switchState(3, 19).
    for (const bool seen : {true, false}) {
        for (const std::int32_t playerState : {9, 10}) {
            auto scene = std::make_unique<Og533Scene>(5);
            Og533Scene &s = *scene;
            s.add(0);
            s.evnpc(18);
            s.npc->cansee = seen;
            s.npc->flags = 0;
            const std::uint32_t target = playerState == 9 ? 5u : 10u;
            std::vector<Row> want{{CanSee, 2, 5, 0, 0, 0}, {SetTarget, 2, target}};
            if (!seen) {
                want.push_back({NpcClearOnAlert, 2});
                want.push_back({GoToIdle, 2});
                want.push_back({SetTarget, 2, 10});
            }
            og533Expect(seen ? "Guard EvPlayer 9/10 seen" : "Guard EvPlayer 9/10 not seen", s.player(playerState), want);
            og533Check("Guard EvPlayer 9/10 state", s.state() == (seen ? 8u : 3u));
            og533Check("Guard EvPlayer 9/10 flags", s.npc->flags == (seen ? 0x80u : 0x180u));
            for (std::int32_t other : {0, 2, 4, 11})
                og533Expect("Guard EvPlayer other", s.player(other), {});
        }
    }
    {
        auto scene = std::make_unique<Og533Scene>(5);
        Og533Scene &s = *scene;
        s.add(0);
        s.fx.playerPresent = false;
        s.npc->cansee = true;
        bool threw = false;
        try {
            s.player(10); // canSeeLevelObject(GetPlayer()->getVehicle()) with no NULL test (0x341f68..0x341f70)
        } catch (const std::logic_error &) {
            threw = true;
        }
        og533Check("Guard EvPlayer 10 reads getVehicle of the Player", threw);
    }
}

// OG-704: the Player has no car (PlayerTest::getVehicle 0x301231 answers NULL in a cinematic that is not skipped). The
// original hands the NULL to canSeeLevelObject 0x317381, which reads address 0 at 0x3173c0. The port's guard looks for
// the Player instead (deviation, AI.md).
void og704Guard()
{
    for (const std::int32_t playerState : {9, 10}) {
        auto scene = std::make_unique<Og533Scene>(5);
        Og533Scene &s = *scene;
        s.add(0);
        s.evnpc(18);
        s.fx.playerVehicleId = 0;
        s.npc->cansee = true;
        og533Expect("OG-704 Guard EvPlayer 9/10 without a car looks for the Player", s.player(playerState),
                    {{CanSee, 2, 10, 0, 0, 0}, {SetTarget, 2, playerState == 9 ? 0u : 10u}});
        og533Check("OG-704 a guard who sees him stays in his state", s.state() == 8 && (s.npc->flags & 0x180u) == 0x80u);
    }
}

// OG-678: more controllers than pendingDetaches[200] has room for, over the real EventManager.
struct Og678Scene {
    static constexpr std::int32_t count = 150; // 300 detaches and more, 151 receivers at most in a group
    Fixture fx;
    RetailEventManager events;
    RetailAiEventManagerBinding binding{events};
    RetailAiManager manager{binding, fx};
    std::vector<FakeNpc *> npcs;
    Og678Scene()
    {
        for (std::int32_t i = 0; i < count; ++i) {
            auto n = std::make_unique<FakeNpc>(fx);
            n->id = std::uint32_t(1000 + i);
            n->category = std::array<std::int32_t, 4>{0, 1, 5, 6}[std::size_t(i % 4)];
            npcs.push_back(n.get());
            fx.npcs[n->id] = std::move(n);
            manager.addAI(*npcs.back(), 4);
            events.refresh();
        }
    }
    std::size_t attached(std::int32_t id) const
    {
        for (std::int32_t g = 0; g < events.groupCount(); ++g)
            if (events.groupEventId(g) == id)
                return events.receivers(g).size();
        return 0;
    }
};

// Dispatched to first, it fills pendingDetaches with entries of nobody, then deletes a controller.
struct Og678Filler final : RetailEventReceiver {
    RetailAiManager &manager;
    FakeNpc &victim;
    bool refused = false;
    Og678Filler(RetailAiManager &m, FakeNpc &v) : manager(m), victim(v) {}
    void onEvent(const RetailEvent &, RetailEventManager &events) override
    {
        while (events.pendingDetachCount() < RetailEventManager::capacity - 1)
            events.detach(678, this);
        try {
            manager.removeAI(victim);
        } catch (const RetailEventError &) {
            refused = true;
        }
    }
};

void og678Detaches()
{
    {
        auto s = std::make_unique<Og678Scene>();
        og533Check("OG-678 every controller is attached", s->attached(22) == std::size_t(Og678Scene::count));
        s->manager.clean();
        og533Check("OG-678 clean leaves room in the queue",
                   s->events.pendingDetachCount() <= RetailEventManager::capacity / 2 + 10);
        s->events.refresh();
        og533Check("OG-678 clean detaches everybody", s->events.groupCount() == 0 && s->manager.npcControllers().empty());
    }
    {
        auto s = std::make_unique<Og678Scene>();
        std::vector<const RetailEventReceiver *> stay;
        std::size_t index = 0;
        for (const auto &c : s->manager.npcControllers())
            if (index++ % 5 == 0)
                stay.push_back(c.get());
        std::int32_t most = 0;
        for (std::int32_t i = 0; i < Og678Scene::count; ++i) {
            if (i % 5 == 0)
                continue;
            s->manager.removeAI(*s->npcs[std::size_t(i)]); // EvNPCDeath / EvNPCDespawn delete in the same way
            most = std::max(most, s->events.pendingDetachCount());
        }
        og533Check("OG-678 half of the queue stays free", most <= RetailEventManager::capacity / 2 + 6);
        s->events.refresh();
        std::vector<const RetailEventReceiver *> left;
        for (std::int32_t g = 0; g < s->events.groupCount(); ++g)
            if (s->events.groupEventId(g) == 22)
                for (const auto *r : s->events.receivers(g))
                    left.push_back(r);
        og533Check("OG-678 the others stay attached, in their order", left == stay);
        s->manager.clean();
        s->events.refresh();
    }
    {
        auto s = std::make_unique<Og678Scene>();
        Og678Filler filler(s->manager, *s->npcs[3]);
        s->events.attachNow(679, &filler);
        s->events.raise(RetailEvent(679));
        og533Check("OG-678 a full queue in a dispatch is refused before the destructor", filler.refused);
        og533Check("OG-678 the controller is still there",
                   s->manager.npcControllers().size() == std::size_t(Og678Scene::count));
        s->events.detachNow(679, &filler);
        s->manager.clean();
        s->events.refresh();
        og533Check("OG-678 clean after the refusal", s->events.groupCount() == 0);
    }
    {
        // EvVehicleDestroyed / EvVehicleDeactivated delete a vehicle's controller.
        auto s = std::make_unique<Og678Scene>();
        s->manager.clean();
        s->events.refresh();
        std::vector<FakeVehicle *> cars;
        for (std::int32_t i = 0; i < Og678Scene::count; ++i) {
            auto v = std::make_unique<FakeVehicle>(s->fx);
            v->id = std::uint32_t(2000 + i);
            cars.push_back(v.get());
            s->fx.vehicles[v->id] = std::move(v);
            s->manager.addAI(*cars.back(), 1);
            s->events.refresh();
        }
        og533Check("OG-678 every vehicle controller is attached", s->attached(22) == std::size_t(Og678Scene::count));
        std::int32_t most = 0;
        for (auto *v : cars) {
            s->manager.removeAI(*v);
            most = std::max(most, s->events.pendingDetachCount());
        }
        og533Check("OG-678 half of the queue stays free for vehicles", most <= RetailEventManager::capacity / 2 + 6);
        s->events.refresh();
        og533Check("OG-678 every vehicle controller is detached", s->events.groupCount() == 0);
    }
}

// The policeman's EvPlayer 2 (a shot of the Player): 30 m in space, the limit included (CopController::onEvent
// 0x3414c4 and CopVehicleController::onEvent, __aeabi_fcmple with the literals 0x4b095440 at 0x3416c4 / 0x341d08).
void copHearsShot()
{
    auto scene = std::make_unique<Og533Scene>(2);
    auto &fx = scene->fx;
    fx.playerPos = {100, -200, 50};
    for (const auto &[offset, heard] : {std::pair<RetailAiPoint, bool>{{0, 0, 0}, true}, {{3000, 0, 0}, true},
                                        {{0, -3000, 0}, true}, {{0, 0, 3000}, true}, {{3001, 0, 0}, false},
                                        {{0, 0, -3001}, false}, {{2000, 2000, 1000}, true}, {{2000, 2000, 1001}, false}})
        og533Check("a policeman hears the Player's shot within 30 m",
                   retailCopHearsPlayerShot(fx, {fx.playerPos[0] + offset[0], fx.playerPos[1] + offset[1],
                                                 fx.playerPos[2] + offset[2]}) == heard);
}

int runOg533()
{
    og533Bad = 0;
    og533Checks = 0;
    for (auto [name, part] : {std::pair{"CivAgressive", &og533CivAgressive}, std::pair{"Guard", &og533Guard},
                              std::pair{"OG-704 Guard", &og704Guard}, std::pair{"OG-678 detaches", &og678Detaches},
                              std::pair{"Player's shot", &copHearsShot}}) {
        try {
            part();
        } catch (const std::exception &e) {
            ++og533Bad;
            std::printf("OG-533 %s checks threw: %s\n", name, e.what());
        }
    }
    std::printf("retail_ai: OG-533 CivAgressive / Guard paths, %d checks, %d failures\n", og533Checks, og533Bad);
    return og533Bad;
}
} // namespace

int main()
{
    failures += runNpcOps();
    failures += detectLimits();
    failures += runOg533();
    const unsigned int *p = retailAiOriginal;
    const unsigned int cases = *p++;
    std::size_t words = 0;
    for (unsigned int i = 0; i < cases; ++i) {
        const unsigned int length = *p++;
        Reader rd{p};
        runCase(int(i), rd);
        p += length;
        words += length;
    }
    std::printf("retail_ai: %u original cases, %zu fixture words, %d failures\n", cases, words, failures);
    return failures ? 1 : 0;
}
