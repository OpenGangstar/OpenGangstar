// OG-307: RetailMissionHooks::explodeVehicle as production binds it (vulkan.cpp explodeCityMissionVehicle):
// Vehicle::explode 0x3130a1 of a Vehicle whose only native owner is its RetailVehicleExplosionStage +900
// byte (OG-294, the production mission car), retailExplodeStageOnlyVehicle.
//
// Original evidence (llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so, Vehicle::explode 0x3130a0..0x313348):
//  * 0x3130ac..0x3130c0: ldrb +900 (0xe1 << 2), `beq 0x3130c2` else `b 0x3132c6` (the epilogue): an
//    exploding Vehicle returns with no call and no store.
//  * otherwise 0x3130c6 strb +900 = 1 and, unconditionally, 0x31325a Explosion::applyExplosionDamage
//    0x32f769, 0x31328e EventManager::raise 0x35494d (EvVehicleDestroyed type 0x14), 0x3132a8
//    cleanupTargetDetection 0x310881 (+344); the +344 word is also read at 0x3130ce. The stage-only Vehicle
//    has none of these, so the call throws before any
//    store (+900 included).
// Checked through the stage's own bytes (begin / finish: explode's gate and postExplosion's stores) and
// through the Script VM: opcode 106 DestroyCar 0x339f54 and opcode 74 SetUsUpTheBomb's condition
// (MissionConditionSetUsUpTheBomb::evaluate 0x337b65) reaching RetailMissionHooks::explodeVehicle.
#include "retail_mission.h"
#include "retail_script_vm.h"
#include "retail_vehicle.h"

#include <cstdint>
#include <iostream>
#include <optional>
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

// The error the stage-only explode throws, or "" when it returned.
template <class Fn> std::string scriptError(Fn&& fn)
{
    try {
        fn();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

void requireUnowned(const std::string& error, std::string_view vehicle, const std::string& what)
{
    require(error.find("unbound host: Vehicle::explode 0x003130a1 (" + std::string(vehicle) + ")") == 0,
            what + ": " + error);
    for (const char* callee : {"Vehicle +344 (0x003130ce", "Explosion::applyExplosionDamage 0x0032f769",
                               "EventManager::raise 0x0035494d (EvVehicleDestroyed)",
                               "Vehicle::cleanupTargetDetection 0x00310881"})
        require(error.find(callee) != std::string::npos, what + " names " + callee + ": " + error);
}

struct StageHost final : RetailVehicleExplosionStage::Host {
    int calls = 0;
    void immobilize() override { ++calls; }
    void hideWheels() override { ++calls; }
};

// The gate over the +900 byte, through the stage's own state.
void gate()
{
    require(scriptError([] { retailExplodeStageOnlyVehicle("aVan_00", true); }).empty(),
            "explode of an exploding Vehicle returns");
    requireUnowned(scriptError([] { retailExplodeStageOnlyVehicle("aVan_00", false); }), "aVan_00",
                   "explode past the gate");

    StageHost host;
    RetailVehicleExplosionStage stage(nullptr, host); // loadExplosion without an animator (+956 NULL)
    const auto explode = [&stage] { retailExplodeStageOnlyVehicle("aPorsche_00", stage.state().exploding); };
    requireUnowned(scriptError(explode), "aPorsche_00", "a car that is not exploding");
    require(!stage.state().exploding && !stage.state().explosionFinished, "the throw stores nothing (+900 stays 0)");
    require(stage.explode(), "the stage's own explode (Vehicle::Update's timer)");
    require(scriptError(explode).empty() && stage.state().exploding && !stage.state().explosionFinished &&
                host.calls == 0,
            "while exploding the explode call returns and changes nothing");

    // postExplosion clears +900 (0x30a2ae): the next explode passes the gate again, as the original.
    RetailVehicleState bytes;
    require(RetailVehicleExplosionStage::begin(bytes), "+900 = 1");
    require(scriptError([&] { retailExplodeStageOnlyVehicle("aVan_00", bytes.exploding); }).empty(), "exploding");
    RetailVehicleExplosionStage::finish(bytes);
    requireUnowned(scriptError([&] { retailExplodeStageOnlyVehicle("aVan_00", bytes.exploding); }), "aVan_00",
                   "after postExplosion");
    require(!bytes.exploding && bytes.explosionFinished, "postExplosion's bytes unchanged by the throw");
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

// Opcodes 106 and 74 with explodeVehicle bound to the stage-only explode of "BombCar".
void opcodes()
{
    for (const bool exploding : {false, true}) {
        for (const uint32_t opcode : {106u, 74u}) {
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
                retailExplodeStageOnlyVehicle(name, exploding);
            };
            std::vector<uint8_t> payload;
            if (opcode == 74) payload = word(1000);
            const auto name = text("BombCar");
            payload.insert(payload.end(), name.begin(), name.end());
            RetailScriptExecution script(CityScriptProgram{{CityScriptCommand{opcode, payload}}});
            script.reset(0, false, 0u);
            const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };
            const auto run = [&] { script.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks); };
            const std::string what = "opcode " + std::to_string(opcode) + (exploding ? " (exploding)" : "");
            if (opcode == 106) {
                const auto error = scriptError(run);
                require(calls == std::vector<std::string>{"BombCar"}, what + ": DestroyCar explodes the named Vehicle");
                if (exploding) require(error.empty(), what + ": " + error);
                else requireUnowned(error, "BombCar", what);
                continue;
            }
            const auto registered = scriptError(run);
            require(registered.empty() && conditions.size() == 1 && calls.empty(),
                    what + ": registers MissionConditionSetUsUpTheBomb without exploding: " + registered);
            require(!conditions.update(1000, false, {}, noLookup).failureCause && calls.empty(), what + ": timer runs");
            std::optional<int32_t> cause;
            const auto error = scriptError([&] { cause = conditions.update(16, false, {}, noLookup).failureCause; });
            require(calls == std::vector<std::string>{"BombCar"}, what + ": the expired bomb explodes its Vehicle");
            if (exploding) {
                require(error.empty() && cause == -1 && conditions.size() == 0,
                        what + ": exploding Vehicle, the condition fails with cause -1: " + error);
            } else {
                requireUnowned(error, "BombCar", what);
            }
        }
    }
}
} // namespace

int main()
{
    try {
        gate();
        opcodes();
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_stage_explode: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_mission_stage_explode: " << checks << " checks passed\n";
    return 0;
}
