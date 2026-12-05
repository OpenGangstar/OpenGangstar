#pragma once

// OG-307 / OG-323 / OG-356: Vehicle::explode 0x003130a1, the one implementation (retailExplodeStageVehicle)
// behind every production Vehicle:
//  * RetailVehicle (retail_vehicle.h), the Vehicle of RetailWorldSession: RetailVehicle::explode is
//    retailExplodeStageVehicle over the vehicle itself (its RetailStageExplodeHost: every callee is one of
//    its own native methods or a RetailVehicleHost row), so the script's Vehicle::explode
//    (RetailWorldScriptVehicles::vehicleExplode) and the vehicle's own callers run it.
//  * the CityRender path's mission car, a Vehicle whose native owner is its explosion stage
//    (RetailVehicleExplosionStage, OG-294: +900 and the explosion timeline) and which has no RetailVehicle
//    (vulkan.cpp CityMissionCarExplosion): its RetailMissionHooks::explodeVehicle (opcodes 106 DestroyCar /
//    74 SetUsUpTheBomb) and the dead car's Vehicle::Update timer (updateCityMissionCarExplosion).
//
// The calls explode makes past its gate, in original order (llvm-objdump --mcpu=arm1136jf-s,
// 0x3130a0..0x313348; after 0x3131fa there is no conditional branch up to the epilogue 0x3132c6), each
// reached through RetailStageExplodeHost.
//
// A stage-owned car's effects / stopDriving / exploded are its CityVehiclePose frame reactions to
// CityVehiclePose::exploded (+421), which only the dead car's timer (CityVehiclePose::updateExplosion) sets,
// before that explode call (OG-323 review). An explode that does not come from the timer (opcodes 106 / 74)
// has no owner of them: its stop names them instead of skipping them.

#include <cstdint>
#include <string_view>

enum class RetailStageExplodeCallee : std::uint8_t {
    stage,                  // 0x3130c6 strb +900 = 1. A stage-owned car's RetailVehicleExplosionStage::explode also
                            //          starts its explosion timeline here (0x313138..0x313160): it has no other
                            //          owner of the effects.
    highlight344,           // 0x3130ce +344 bit 0x10000 -> LevelObject::showHighlight(-1) 0x316d09,
                            //          ScriptManager::displayOnMinimap(false) 0x33e975
    effects,                // 0x3130d4..0x313240 SetMaterialFlag / SetColor(25,25,35,255) x2, with +956 the
                            //          explosion animation (0x313112..0x313160), the +908 damage morph, the
                            //          +0x1a0 damage texture, health = 0, the player's death (0x3131ec),
                            //          SoundManager::playEx(110) 0x313220, Explosion::drawExplosion 0x313240
    applyExplosionDamage,   // 0x31325a Explosion::applyExplosionDamage 0x32f769 (radius 700, damage 800)
    stopDriving,            // 0x313260 Vehicle::stopDriving 0x309189, 0x31326c LevelObject vt+0x70 Stop
    raiseVehicleDestroyed,  // 0x31328e EventManager::raise 0x35494d (EvVehicleDestroyed, type 0x14)
    stopSiren,              // 0x3132a4 Vehicle::stopSiren (+344 bit 27)
    cleanupTargetDetection, // 0x3132a8 Vehicle::cleanupTargetDetection 0x310881 (+344 bit 14)
    exploded,               // 0x3132b2 strb +421 = 1
    hideHighlight,          // 0x3132b6 LevelObject::showHighlight(-1) 0x316d09
    recordDestroyedVehicle, // 0x3132c2 AchievementManager::recordDestroyedVehicle 0x345ae5
};
inline constexpr RetailStageExplodeCallee retailStageExplodeCallees[] = {
    RetailStageExplodeCallee::stage,
    RetailStageExplodeCallee::highlight344,
    RetailStageExplodeCallee::effects,
    RetailStageExplodeCallee::applyExplosionDamage,
    RetailStageExplodeCallee::stopDriving,
    RetailStageExplodeCallee::raiseVehicleDestroyed,
    RetailStageExplodeCallee::stopSiren,
    RetailStageExplodeCallee::cleanupTargetDetection,
    RetailStageExplodeCallee::exploded,
    RetailStageExplodeCallee::hideHighlight,
    RetailStageExplodeCallee::recordDestroyedVehicle,
};
// The callee's original symbol and address, as the unbound-host stop names it.
const char* retailStageExplodeCalleeName(RetailStageExplodeCallee);

class RetailStageExplodeHost {
public:
    virtual ~RetailStageExplodeHost() = default;
    virtual bool exploding() = 0; // Vehicle +900 (0x3130b2)
    // Whether a native owner of the callee exists for this vehicle.
    virtual bool owns(RetailStageExplodeCallee) = 0;
    virtual void call(RetailStageExplodeCallee) = 0;
};

// Explode's gate (0x3130b2 ldrb +900; bne 0x3132c6) returns at once while exploding, which is the whole
// call. Otherwise every callee above must have an owner: if any has none this throws RetailScriptError
// "unbound host: Vehicle::explode 0x003130a1 (<vehicle>): no native owner of <callees>" before any call
// or store (not even +900), so nothing is skipped or applied partially. With all owned, the callees run
// in the order above.
void retailExplodeStageVehicle(std::string_view vehicle, RetailStageExplodeHost&);
