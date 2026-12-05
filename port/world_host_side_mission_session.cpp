#include "world_host_side_mission_session.h"

#include "retail_game_object_manager.h"
#include "retail_text.h"
#include "world_host_ai.h"
#include "world_host_mission_flow.h"
#include "world_session.h"

#include <string>

// OG-281: the session's side missions (world_host_side_mission_session.h lists each owner).

RetailWorldSideMissions::RetailWorldSideMissions(const RetailWorldSideMissionsOwners &owners)
    : o(owners), sessionBinding([session = &owners.session]() -> RetailWorldSession & { return *session; },
                                owners.scriptManager) {
    RetailWorldSession &session = o.session;
    RetailWorldSession *s = &session;
    RetailWorldAi &ai = o.ai;
    const RetailWorldSideMissionWorldOwners world{
        // GameObjectManager::s_gom (GS3DStuff::load step 2) and its three lists.
        [s]() -> RetailGameObjectManager * { return s->loader().manager(); },
        [s]() -> RetailGameObjectManagerLists * {
            auto *gom = s->loader().manager();
            return gom ? &gom->lists() : nullptr;
        },
        [s]() -> RetailLevelObjectTables & { return s->tables(); },
        [s]() -> RetailPlayerObject * { return s->player().get(); },
        session.random(),
        // PhysicAttributes::GetRandomDestination 0x31aa5d over the world's navigation query (RetailWorldAi
        // throws before step 6 built the terrain).
        [&ai]() -> RetailRandomPosition & {
            return ai.randomPosition("PhysicAttributes::GetRandomDestination 0x31aa5d (SideMission::addCheckpoint)");
        },
        o.seats,
        ai.owners().dependencies.npcVehicles,
        session.vehiclePhysics(),
        ai,
        ai.owners().dependencies.characters,
        o.npcHost,
        session.missionHost()};
    const RetailWorldSideMissionUiOwners ui{sessionBinding,
                                           session.hud(),
                                           [this]() -> RetailStringManager & { return strings(); },
                                           o.menu,
                                           o.touchScreen,
                                           session.sound(),
                                           session.applicationStates(),
                                           sideMissions};
    hostPart = std::make_unique<RetailWorldSideMissionHost>(world, ui);
    // The manager's missions read MATERIAL_TYPE_SIDEWALK from the session's table (filled by LoadArrays).
    sideMissions.bindMaterialTypes(session.materialTypes());
}

RetailStringManager &RetailWorldSideMissions::strings() {
    if (!stringManager)
        throw RetailSideMissionError("unbound host: StringManager::getString 0x34bb5d: the application's Application "
                                     "+0x44 StringManager is not bound to the world session's side missions "
                                     "(RetailWorldSideMissions::bindStrings).");
    return *stringManager;
}
