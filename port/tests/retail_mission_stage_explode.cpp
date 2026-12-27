// OG-307 / OG-323: Vehicle::explode 0x3130a1 as retailExplodeStageVehicle (OG-294), the one implementation behind
// RetailVehicle::explode, and the two script ways to it: opcode 106 (DestroyCar) and the bomb of opcode 74
// (SetUsUpTheBomb), as a world session runs them (world_host_script_host_rig.h).
//
// Original evidence (llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so, Vehicle::explode 0x3130a0..0x313348):
//  * 0x3130ac..0x3130c0: ldrb +900 (0xe1 << 2), `beq 0x3130c2` else `b 0x3132c6` (the epilogue): an
//    exploding Vehicle returns with no call and no store.
//  * otherwise, in this order: 0x3130c6 strb +900 = 1 (then the timeline, 0x313138..0x313160); 0x3130ce
//    +344 bit 0x10000 -> showHighlight(-1) / displayOnMinimap; 0x3130d4..0x313240 the effects (material,
//    animation, damage, health, playEx(110), drawExplosion); and after 0x3131fa, with no conditional
//    branch up to 0x3132c6: 0x31325a Explosion::applyExplosionDamage 0x32f769, 0x313260 stopDriving /
//    0x31326c Stop, 0x31328e EventManager::raise 0x35494d (EvVehicleDestroyed, `movs r3, #0x14` at
//    0x313280), 0x3132a4 stopSiren, 0x3132a8 cleanupTargetDetection 0x310881, 0x3132b2 strb +421 = 1,
//    0x3132b6 showHighlight(-1) 0x316d08, 0x3132c2 AchievementManager::recordDestroyedVehicle 0x345ae4.
// A host owning every callee gets them all, in that order (the call log is compared with the call sites);
// a host lacking any gets an unbound-host stop naming exactly the unowned ones, before any call or store.
// OG-356: RetailVehicle owns every callee; tests/retail_vehicle.cpp replays its explode against the original trace.
#include "world_host_script_host_rig.h"

#include "retail_achievements.h"
#include "retail_mission.h"
#include "retail_script_vm.h"
#include "retail_vehicle.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

// The error the explode throws, or "" when it returned.
template <class Fn> std::string scriptError(Fn&& fn)
{
    try {
        fn();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

using Callee = RetailStageExplodeCallee;

// The original call site of each callee (Vehicle::explode 0x3130a0..0x313348).
uint32_t callSite(Callee callee)
{
    switch (callee) {
    case Callee::stage: return 0x3130c6;
    case Callee::highlight344: return 0x3130ce;
    case Callee::effects: return 0x3130d4;
    case Callee::applyExplosionDamage: return 0x31325a;
    case Callee::stopDriving: return 0x313260;
    case Callee::exploded: return 0x3132b2;
    case Callee::raiseVehicleDestroyed: return 0x31328e;
    case Callee::stopSiren: return 0x3132a4;
    case Callee::cleanupTargetDetection: return 0x3132a8;
    case Callee::hideHighlight: return 0x3132b6;
    case Callee::recordDestroyedVehicle: return 0x3132c2;
    }
    throw std::logic_error("callee");
}

const std::vector<Callee> allCallees(std::begin(retailStageExplodeCallees), std::end(retailStageExplodeCallees));

RetailAchievements catalog()
{
    RetailAchievements achievements;
    achievements.stats.resize(50);
    return achievements;
}

// The mission car as a stage owner: its RetailVehicleExplosionStage (immobilize / hideWheels counted), the
// AchievementManager when present, and the callees the test says are owned.
struct CarHost final : RetailVehicleExplosionStage::Host, RetailStageExplodeHost {
    CarHost(std::set<Callee> owned, bool withAchievements)
        : owned(std::move(owned)), stage(nullptr, *this)
    {
        if (withAchievements) achievements.emplace(catalog());
    }
    void immobilize() override { ++stageCalls; }
    void hideWheels() override { ++stageCalls; }
    bool exploding() override
    {
        ++gateReads;
        return stage.state().exploding;
    }
    bool owns(Callee callee) override
    {
        ++ownershipQueries;
        if (callee == Callee::recordDestroyedVehicle) return owned.count(callee) && achievements.has_value();
        return owned.count(callee) != 0;
    }
    void call(Callee callee) override
    {
        log.push_back(callee);
        if (callee == Callee::stage) require(stage.explode(), "the stage's explode passes its own gate");
        if (callee == Callee::recordDestroyedVehicle) achievements->recordDestroyedVehicle();
    }

    std::set<Callee> owned;
    RetailVehicleExplosionStage stage;
    std::optional<RetailAchievementState> achievements;
    std::vector<Callee> log;
    int stageCalls = 0;
    int gateReads = 0;
    int ownershipQueries = 0;
};

const std::set<Callee> everyOwned(allCallees.begin(), allCallees.end());
// The callees the stop names, in the order it names them.
std::vector<Callee> named(const std::string& error)
{
    std::vector<std::pair<size_t, Callee>> found;
    for (const auto callee : allCallees)
        if (const auto at = error.find(retailStageExplodeCalleeName(callee)); at != std::string::npos)
            found.emplace_back(at, callee);
    std::sort(found.begin(), found.end());
    std::vector<Callee> result;
    for (const auto& entry : found) result.push_back(entry.second);
    return result;
}

void requireStop(const std::string& error, std::string_view vehicle, const std::vector<Callee>& unowned,
                 const std::string& what)
{
    require(error.find("unbound host: Vehicle::explode 0x003130a1 (" + std::string(vehicle) + "): no native owner of ") ==
                0,
            what + ": " + error);
    require(named(error) == unowned, what + " names exactly the unowned callees in call order: " + error);
}

void order()
{
    require(allCallees.size() == 11 && allCallees.front() == Callee::stage &&
                allCallees.back() == Callee::recordDestroyedVehicle,
            "the eleven hosted callees of Vehicle::explode");
    for (size_t i = 1; i < allCallees.size(); ++i)
        require(callSite(allCallees[i - 1]) < callSite(allCallees[i]),
                "callee order follows the original call sites");
    for (const auto callee : allCallees)
        require(std::string(retailStageExplodeCalleeName(callee)).find("0x00") != std::string::npos,
                "each callee names its original address");
}

// Every callee owned (as RetailVehicle, the RetailWorldSession Vehicle, owns them, OG-356): the whole
// tail runs once, in the original order, and the gate holds afterwards.
void fullTail()
{
    CarHost host(everyOwned, true);
    const auto before = host.achievements->stat(12);
    require(scriptError([&] { retailExplodeStageVehicle("aPickup_00", host); }).empty(), "owned explode returns");
    require(host.log == allCallees, "the timer / DestroyCar explode runs the whole tail in the original order");
    require(host.stage.state().exploding && !host.stage.state().explosionFinished, "+900 = 1");
    require(host.achievements->stat(12) == before + 1, "recordDestroyedVehicle: incrementStat(12, 1)");
    require(host.stageCalls == 0, "no postExplosion without the explosion timeline (+956 NULL)");

    // A second explode (the bomb or DestroyCar on the burning car): the gate returns with no call.
    const auto queries = host.ownershipQueries;
    require(scriptError([&] { retailExplodeStageVehicle("aPickup_00", host); }).empty(), "exploding returns");
    require(host.log == allCallees && host.ownershipQueries == queries && host.achievements->stat(12) == before + 1,
            "the exploding Vehicle's explode calls and queries nothing");
}

// A host that lacks callees: they are named (in call order) and nothing is called.
void ownership()
{
    // Without the AchievementManager, recordDestroyedVehicle is named.
    CarHost bare(everyOwned, false);
    requireStop(scriptError([&] { retailExplodeStageVehicle("aVan_00", bare); }), "aVan_00",
                {Callee::recordDestroyedVehicle}, "no AchievementManager");
    CarHost none({}, false);
    requireStop(scriptError([&] { retailExplodeStageVehicle("aPickup_00", none); }), "aPickup_00", allCallees,
                "no owner at all");

    // Each single unowned callee is named alone and stops the whole call.
    for (const auto missing : allCallees) {
        auto owned = everyOwned;
        owned.erase(missing);
        CarHost one(owned, true);
        requireStop(scriptError([&] { retailExplodeStageVehicle("aPorsche_00", one); }), "aPorsche_00", {missing},
                    std::string("only ") + retailStageExplodeCalleeName(missing) + " unowned");
        require(one.log.empty() && !one.stage.state().exploding, "a single unowned callee: nothing is called");
    }

    // The gate is read before ownership: an exploding vehicle returns even with every callee unowned.
    CarHost exploding({}, false);
    require(exploding.stage.explode(), "the stage's own +900 store");
    require(scriptError([&] { retailExplodeStageVehicle("aVan_00", exploding); }).empty() && exploding.log.empty() &&
                exploding.ownershipQueries == 0,
            "explode of an exploding Vehicle returns before any ownership check");

    // postExplosion clears +900 (0x30a2ae): the next explode passes the gate again, as the original.
    RetailVehicleState bytes;
    require(RetailVehicleExplosionStage::begin(bytes), "+900 = 1");
    RetailVehicleExplosionStage::finish(bytes);
    require(!bytes.exploding && bytes.explosionFinished, "postExplosion: +900 = 0, +901 = 1");
}

// Opcodes 106 and 74 on a native Vehicle, with and without an earlier explode (the dead car's own timer).
void opcodes()
{
    using namespace script_rig;
    for (const bool timerFirst : {false, true}) {
        for (const uint32_t opcode : {106u, 74u}) {
            ScriptHostRig rig;
            // Not enabled: the rig's Vehicle has no bodies, which Vehicle::Stop 0x31326c writes for an enabled one
            // (tests/retail_vehicle.cpp has the whole explode with them).
            auto& car = rig.vehicle("BombCar", {}, 0);
            const std::string what = "opcode " + std::to_string(opcode) + (timerFirst ? " after the timer" : "");
            const auto destroyed = rig.achievementState.stat(12);
            if (timerFirst) car.explode();
            require(car.state().exploding == timerFirst, what + ": +900");
            rig.log.take();
            auto script = rig.run({{{opcode, opcode == 74 ? scriptPayload(1000, "BombCar") : scriptPayload("BombCar")}}});
            script->vm().executeRunningScripts(16);
            require(script->state(0) == RetailScriptState::locked, what + ": done");
            if (opcode == 74) {
                require(rig.conditionList.size() == 1 && rig.log.take().empty(),
                        what + ": registers MissionConditionSetUsUpTheBomb without exploding");
                require(rig.missionCallees.evaluateCondition(0, 1000) && rig.log.take().empty(), what + ": timer runs");
                require(!rig.missionCallees.evaluateCondition(0, 16) && rig.missionCallees.conditionCause(0) == -1,
                        what + ": the condition fails with cause -1");
            }
            // The script's explode adds the whole tail once (not after the timer: the gate +900 returns).
            const auto rows = rig.log.take();
            std::string all;
            for (const auto& row : rows) all += row + " | ";
            require(!rows.empty() && rows.front() == "explode BombCar", what + ": the named Vehicle: " + all);
            require(car.state().exploding && rig.achievementState.stat(12) == destroyed + 1,
                    what + ": +900 = 1, recordDestroyedVehicle 0x3132c2 once");
            if (timerFirst) {
                require(rows.size() == 1, what + ": an exploding Vehicle calls nothing: " + all);
                continue;
            }
            const std::vector<std::string> tail{"vehicle playSound 110", "vehicle drawExplosion",
                                                "vehicle applyExplosionDamage 700 800",
                                                "vehicle raise EvVehicleDestroyed", "vehicle recordDestroyedVehicle"};
            std::vector<std::string> got;
            for (const auto& row : rows)
                if (std::find(tail.begin(), tail.end(), row) != tail.end()) got.push_back(row);
            require(got == tail && rows.back() == tail.back(), what + ": the tail in the order of the call sites: " + all);
        }
    }
}
} // namespace

int main()
{
    try {
        order();
        fullTail();
        ownership();
        opcodes();
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_stage_explode: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_mission_stage_explode: " << checks << " checks passed\n";
    return 0;
}
