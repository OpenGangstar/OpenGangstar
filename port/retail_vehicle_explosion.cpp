#include "retail_vehicle_explosion.h"

#include "retail_script_error.h"

#include <stdexcept>
#include <string>

// OG-307 / OG-323 / OG-356: Vehicle::explode 0x3130a1 (llvm-objdump --mcpu=arm1136jf-s). 0x3130ac..0x3130c0:
// `ldrb r3, [r0, #900]; cmp r3, #0; beq 0x3130c2; b 0x3132c6` (the epilogue). After 0x3131fa there is no
// conditional branch up to 0x3132c6: the tail from applyExplosionDamage to recordDestroyedVehicle is
// unconditional. The rest, in call order:
//   0x3130c6 strb +900 = 1;
//   0x3130ce +344 bit 0x10000 -> 0x31332a LevelObject::showHighlight(-1) 0x316d09 / ScriptManager::
//            displayOnMinimap(this, false, true) 0x33e975, back to 0x3130d4;
//   0x3130ec..0x313160 SetMaterialFlag / SetColor(25,25,35,255) / enableSkinning / toggleInterior /
//            enableBackfaceCulling / the explosion timeline; 0x313162 the +908 damage morph; 0x3131cc the
//            +0x1a0 damage texture; 0x3131e2 health = 0; 0x3131ec PlayerTest +0xe0 = 0;
//            0x313220 SoundManager::playEx(110); 0x313240 Explosion::drawExplosion 0x32f6dd;
//   0x31325a Explosion::applyExplosionDamage 0x32f769 (radius 700, damage 800);
//   0x313260 Vehicle::stopDriving 0x309188, 0x31326c LevelObject vt+0x70 Stop;
//   0x31328e EventManager::raise 0x35494d (EvVehicleDestroyed, type 0x14), 0x31329a the event's destructor;
//   0x3132a4 stopSiren / 0x3132a8 cleanupTargetDetection 0x310881 (+344 bits 27 / 14);
//   0x3132b2 +421 = 1, 0x3132b6 showHighlight(-1);
//   0x3132c2 AchievementManager::recordDestroyedVehicle 0x345ae5.
const char* retailStageExplodeCalleeName(RetailStageExplodeCallee callee)
{
    switch (callee) {
    case RetailStageExplodeCallee::stage:
        return "Vehicle +900 / explosion timeline (0x003130c6, 0x00313138)";
    case RetailStageExplodeCallee::highlight344:
        return "Vehicle +344 (0x003130ce, showHighlight 0x00316d09 / ScriptManager::displayOnMinimap 0x0033e975)";
    case RetailStageExplodeCallee::effects:
        return "Vehicle::explode effects 0x003130d4..0x00313240 (wreck material, explosion animation, damage, "
               "health = 0, player death, SoundManager::playEx(110), Explosion::drawExplosion 0x0032f6dd)";
    case RetailStageExplodeCallee::applyExplosionDamage:
        return "Explosion::applyExplosionDamage 0x0032f769";
    case RetailStageExplodeCallee::stopDriving:
        return "Vehicle::stopDriving 0x00309189 / Stop (0x00313260, 0x0031326c)";
    case RetailStageExplodeCallee::raiseVehicleDestroyed:
        return "EventManager::raise 0x0035494d (EvVehicleDestroyed)";
    case RetailStageExplodeCallee::stopSiren:
        return "Vehicle::stopSiren (0x003132a4, +344 bit 27)";
    case RetailStageExplodeCallee::cleanupTargetDetection:
        return "Vehicle::cleanupTargetDetection 0x00310881 (+344)";
    case RetailStageExplodeCallee::exploded:
        return "Vehicle +421 (0x003132b2)";
    case RetailStageExplodeCallee::hideHighlight:
        return "LevelObject::showHighlight 0x00316d09 (-1, 0x003132b6)";
    case RetailStageExplodeCallee::recordDestroyedVehicle:
        return "AchievementManager::recordDestroyedVehicle 0x00345ae5";
    }
    throw std::logic_error("Unknown Vehicle::explode callee.");
}

void retailExplodeStageVehicle(std::string_view vehicle, RetailStageExplodeHost& host)
{
    if (host.exploding()) return; // 0x3130be..0x3130c0 -> 0x3132c6
    std::string unowned;
    for (const auto callee : retailStageExplodeCallees) {
        if (host.owns(callee)) continue;
        if (!unowned.empty()) unowned += ", ";
        unowned += retailStageExplodeCalleeName(callee);
    }
    if (!unowned.empty())
        throw RetailScriptError("unbound host: Vehicle::explode 0x003130a1 (" + std::string(vehicle) +
                                "): no native owner of " + unowned);
    for (const auto callee : retailStageExplodeCallees) host.call(callee);
}
