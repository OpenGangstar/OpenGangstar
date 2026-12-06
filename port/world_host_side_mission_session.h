#pragma once

// OG-281: the side missions of the world session. RetailWorldSideMissions is the session part that owns
// SideMissionManager's state (RetailSideMissionManager, retail_side_mission.h) and composes its production
// RetailSideMissionHost (the K39 world part plus the K40 part, RetailWorldSideMissionHost) over the session's
// owners, with the manager bound to the session's PhysicAttributes::MATERIAL_TYPE_* table
// (RetailSideMissionManager::bindMaterialTypes).
//
// The original owner. SideMissionManager is a class of statics in SideMissionManager.cpp (s_ambulanceSideMission,
// s_deliverySideMission, s_taxiSideMission, s_currentMission, s_step, s_nextMissionTimer: .bss, zero at load; the
// TU's static initializer 0x347e2c / 0x347ce8 constructs none of them). The retail binary never runs it: there is
// no BL to SideMissionManager::init 0x347b01, update 0x347bad, start 0x347b69, draw 0x34783d or clean 0x347ab1,
// and no GOT entry, vtable or data word holds their addresses (only .dynsym / .symtab do). The only calls into
// SideMissionManager are GSSideMissionMenu::update 0x2e365d's stop 0x2e36b4 and confirm 0x2e36f6, and that state
// is pushed only by pushState<GSSideMissionMenu> 0x347a31, called only from SideMissionManager::start
// (SIDE_MISSIONS.md "Production binding"). So the session has no construction, update or teardown point to
// call: it owns the zero state (no missions, s_step 0, s_nextMissionTimer 0) for the world's lifetime and adds
// no GS3DStuff::load / update / draw caller. Native deviation: the statics are application-lifetime in the
// original; here they live with the world session that owns every owner the host reaches.
//
// The owners of each host row (resolved per call where the original reads a static or a singleton):
//   K39  gom / lists       GameObjectManager::s_gom: the session loader's manager (NULL before step 2)
//        tables            LevelObject::s_type: RetailWorldSession::tables
//        player            PlayerTest::GetPlayer 0x300dc9: RetailWorldSession::player (NULL before step 9)
//        random            lrand48: the application stream (RetailWorldSession::random)
//        randomDestinations  PhysicAttributes::GetRandomDestination 0x31aa5d: the K21 RetailWorldAi's
//                          randomPosition (throws before step 6's terrain)
//        seats             K20 RetailSpawnSeatVehicles (the session's borrowed spawnSeats)
//        npcVehicles / characters  the K21 RetailWorldAi's K20 / K17 dependencies
//        physics           K09 RetailWorldVehiclePhysics (PhysicAttributes::Init / GetHeight)
//        ai                K21 RetailWorldAi (AIManager::getInstance and the NPC AI views)
//        npcHost           K17 RetailNpcHost (the session's borrowed facade)
//        mission           K30 RetailWorldMissionHost (PlayerTest::addCash 0x301389)
//   K40  session           RetailWorldSideMissionSessionBinding over the session (ScriptManager Script table,
//                          Mission, Player, K13 state) and the application ScriptManager it binds
//                          (RetailWorldSession::bindScriptManager: ScriptManager::pause / resume)
//        hud               K11 RetailWorldSession::hud
//        strings           Application +0x44 StringManager: bound by the session from RetailWorldSessionOwners::strings
//                          (OG-407; bindStrings); unbound,
//                          StringManager::getString 0x34bb5d throws naming it
//        menu / touchScreen  the application MenuManager, TouchScreenBase
//        states            the session's RetailApplicationStates over the application StateMachine (pushState<GSFade>
//                          0x346cc1 OG-285b, pushState<GSSideMissionMenu>, popState)
//        sound             K12 RetailWorldSession::sound
//        sideMissions      this part's RetailSideMissionManager
//
// setConfirmMessage / confirmed (the MenuFX Confirm state) and pushFade (GSFade) are OG-285b's owners; pushFade
// throws naming pushState<GSFade> 0x346cc1 until the application binds a RetailGSMenusHost (bindMenus).

#include "world_host_side_mission_ui.h"

#include <functional>
#include <memory>

class RetailNpcHost;
class RetailSpawnSeatVehicles;
class RetailStringManager;
class RetailWorldAi;
class RetailWorldScriptManagerInstance;
class RetailWorldSession;
class TouchScreenBase;
class RetailMenuManager;

// What the session lends the part: itself (its parts, resolved per call) and the application owners it
// borrows (RetailWorldSessionOwners), each of which outlives the session.
struct RetailWorldSideMissionsOwners {
    RetailWorldSession &session;
    RetailWorldAi &ai;                   // K21 (and its K17 / K20 dependencies)
    RetailSpawnSeatVehicles &seats;      // K20
    RetailNpcHost &npcHost;              // K17
    RetailMenuManager &menu;             // MenuManager::getInstance
    TouchScreenBase &touchScreen;        // Application +0x2c
    // The application ScriptManager the session binds (RetailWorldSession::bindScriptManager); the callee
    // names the row (unbound it throws).
    std::function<RetailWorldScriptManagerInstance &(const char *callee)> scriptManager;
};

class RetailWorldSideMissions {
  public:
    // Builds the host over the session's K09 / K11 / K12 / K30 parts (they must exist) and binds the manager
    // to the session's MATERIAL_TYPE_* table.
    explicit RetailWorldSideMissions(const RetailWorldSideMissionsOwners &);
    RetailWorldSideMissions(const RetailWorldSideMissions &) = delete;
    RetailWorldSideMissions &operator=(const RetailWorldSideMissions &) = delete;

    RetailSideMissionManager &manager() { return sideMissions; } // SideMissionManager's statics
    RetailWorldSideMissionHost &host() { return *hostPart; }
    // Application +0x44 StringManager (nullptr unbinds). It must outlive the host's getString calls.
    void bindStrings(RetailStringManager *strings) { stringManager = strings; }
    // A GSSideMissionMenu the host pushed that the StateMachine still holds (the session pops it with the
    // other states it owns before its teardown).
    bool menuLive() const { return hostPart->sideMissionMenu() != nullptr; }

  private:
    RetailStringManager &strings();

    RetailWorldSideMissionsOwners o;
    RetailSideMissionManager sideMissions;
    RetailStringManager *stringManager = nullptr;
    RetailWorldSideMissionSessionBinding sessionBinding;
    std::unique_ptr<RetailWorldSideMissionHost> hostPart;
};
