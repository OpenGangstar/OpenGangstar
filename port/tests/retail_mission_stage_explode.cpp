// OG-307 / OG-323: Vehicle::explode 0x3130a1 of a Vehicle whose native owner is its
// RetailVehicleExplosionStage (OG-294, the production mission car): retailExplodeStageVehicle, the one
// implementation behind both production callers (vulkan.cpp explodeCityMissionCar): the dead car's
// Vehicle::Update timer (updateCityMissionCarExplosion) and RetailMissionHooks::explodeVehicle
// (explodeCityMissionVehicle: opcodes 106 DestroyCar / 74 SetUsUpTheBomb).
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
// Production's ownership (vulkan.cpp CityMissionCarExplosion::owns: the stage, the effects / stopDriving /
// exploded once CityVehiclePose::exploded is set (the timer path only) and CityRender::achievements) is the
// `production` case. OG-356: RetailVehicle (every callee owned) is the `fullTail` case; tests/retail_vehicle.cpp
// replays its explode against the original trace.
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

// Production (vulkan.cpp CityMissionCarExplosion::owns): the timer path, after CityVehiclePose::exploded, owns the
// effects, stopDriving and exploded too; opcodes 106 / 74 (no CityVehiclePose::exploded) own only the stage,
// hideHighlight and the AchievementManager. OG-334: hideHighlight (0x3132b6) is OG-306's mission car marks on
// both paths.
const std::set<Callee> productionOwned{Callee::stage, Callee::effects, Callee::stopDriving, Callee::exploded,
                                       Callee::hideHighlight, Callee::recordDestroyedVehicle};
const std::set<Callee> productionScriptOwned{Callee::stage, Callee::hideHighlight, Callee::recordDestroyedVehicle};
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

std::vector<Callee> without(std::set<Callee> owned)
{
    std::vector<Callee> result;
    for (const auto callee : allCallees)
        if (!owned.count(callee)) result.push_back(callee);
    return result;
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

// Production's owners: the stage, the effects / stopDriving / exploded (timer path), the mission car marks'
// hideHighlight (OG-334) and the AchievementManager. The others stop the explode before any call.
void production()
{
    CarHost host(productionOwned, true);
    const auto before = host.achievements->stat(12);
    const auto error = scriptError([&] { retailExplodeStageVehicle("aPickup_00", host); });
    requireStop(error, "aPickup_00",
                {Callee::highlight344, Callee::applyExplosionDamage, Callee::raiseVehicleDestroyed, Callee::stopSiren,
                 Callee::cleanupTargetDetection},
                "production ownership");
    require(host.log.empty() && !host.stage.state().exploding && !host.stage.state().explosionFinished &&
                host.achievements->stat(12) == before,
            "the stop calls nothing and stores nothing (+900 stays 0, stat 12 unchanged)");

    // Opcodes 106 / 74 on a car whose CityVehiclePose has not exploded: effects, stopDriving and exploded
    // have no owner and are named (in call order) instead of being skipped.
    CarHost script(productionScriptOwned, true);
    requireStop(scriptError([&] { retailExplodeStageVehicle("aPickup_00", script); }), "aPickup_00",
                {Callee::highlight344, Callee::effects, Callee::applyExplosionDamage, Callee::stopDriving,
                 Callee::raiseVehicleDestroyed, Callee::stopSiren, Callee::cleanupTargetDetection, Callee::exploded},
                "production ownership without the timer (script explode)");
    require(script.log.empty() && !script.stage.state().exploding, "the script stop calls nothing");

    // Without the AchievementManager, recordDestroyedVehicle is named too.
    CarHost bare(productionOwned, false);
    requireStop(scriptError([&] { retailExplodeStageVehicle("aVan_00", bare); }), "aVan_00",
                without({Callee::stage, Callee::effects, Callee::stopDriving, Callee::exploded, Callee::hideHighlight}),
                "no AchievementManager");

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

std::vector<uint8_t> word(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}
std::vector<uint8_t> text(std::string_view value)
{
    auto bytes = word(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

const RetailMissionTargetLookup noLookup = [](std::string_view name) -> std::optional<RetailMissionTargetState> {
    throw std::logic_error("SetUsUpTheBomb looked up a target by name: " + std::string(name));
};

// Opcodes 106 and 74 with explodeVehicle bound to the same explode of "BombCar" (production ownership),
// both before and after the car's own timer explode.
void opcodes()
{
    for (const bool owned : {false, true}) {
        for (const bool timerFirst : {false, true}) {
            for (const uint32_t opcode : {106u, 74u}) {
                CarHost car(owned ? everyOwned : timerFirst ? productionOwned : productionScriptOwned, true);
                if (timerFirst) {
                    // The dead car's Vehicle::Update timer: the same call, through the same host.
                    const auto timer = scriptError([&] { retailExplodeStageVehicle("BombCar", car); });
                    if (!owned) {
                        requireStop(timer, "BombCar", without(productionOwned), "the timer explode");
                        continue; // the stop ends the frame: no script runs after it
                    }
                    require(timer.empty() && car.log == allCallees, "the timer explode runs the whole tail");
                }
                const auto logged = car.log.size();
                RetailScriptObjectIndex objects;
                objects.category.fill(-1);
                RetailScriptObjectRecord record;
                record.tag = 3; // Vehicle
                record.metatype = 0;
                objects.category[0] = record.tag;
                objects.objects.emplace("BombCar", record);
                RetailTravelHooks travel;
                travel.objects = &objects;
                RetailMissionTextState missionText;
                travel.missionText = &missionText;
                RetailMissionConditions conditions;
                RetailMissionHooks hooks;
                hooks.conditions = &conditions;
                std::vector<std::string> calls;
                hooks.explodeVehicle = [&](std::string_view name) {
                    calls.emplace_back(name);
                    retailExplodeStageVehicle(name, car);
                };
                std::vector<uint8_t> payload;
                if (opcode == 74) payload = word(1000);
                const auto name = text("BombCar");
                payload.insert(payload.end(), name.begin(), name.end());
                RetailScriptExecution script(CityScriptProgram{{CityScriptCommand{opcode, payload}}});
                script.reset(0, false, 0u);
                const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };
                const auto run = [&] { script.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks); };
                const std::string what = "opcode " + std::to_string(opcode) + (owned ? " (owned)" : "") +
                    (timerFirst ? " after the timer" : "");
                // The script's explode adds the whole tail once (not after the timer: the gate returns).
                const auto expectTail = [&](const std::string& error) {
                    if (owned) {
                        require(error.empty(), what + ": " + error);
                        const std::vector<Callee> tail(car.log.begin() + static_cast<std::ptrdiff_t>(logged),
                                                       car.log.end());
                        require(tail == (timerFirst ? std::vector<Callee>{} : allCallees), what + ": the tail");
                    } else {
                        requireStop(error, "BombCar", without(productionScriptOwned), what);
                        require(car.log.empty(), what + ": nothing called");
                    }
                };
                if (opcode == 106) {
                    const auto error = scriptError(run);
                    require(calls == std::vector<std::string>{"BombCar"}, what + ": DestroyCar explodes the named Vehicle");
                    expectTail(error);
                    continue;
                }
                const auto registered = scriptError(run);
                require(registered.empty() && conditions.size() == 1 && calls.empty(),
                        what + ": registers MissionConditionSetUsUpTheBomb without exploding: " + registered);
                require(!conditions.update(1000, false, {}, noLookup).failureCause && calls.empty(), what + ": timer runs");
                std::optional<int32_t> cause;
                const auto error = scriptError([&] { cause = conditions.update(16, false, {}, noLookup).failureCause; });
                require(calls == std::vector<std::string>{"BombCar"}, what + ": the expired bomb explodes its Vehicle");
                expectTail(error);
                if (owned)
                    require(cause == -1 && conditions.size() == 0, what + ": the condition fails with cause -1");
            }
        }
    }
}
} // namespace

int main()
{
    try {
        order();
        fullTail();
        production();
        opcodes();
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_stage_explode: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_mission_stage_explode: " << checks << " checks passed\n";
    return 0;
}
