#pragma once

// OG-219 (cluster K32, HOST_INVENTORY.md): the production wanted-level and drive-well condition hosts.
//
// RetailWorldWantedHost is the world's RetailWantedHost (retail_wanted.h): the callees of the ported
// WantedLevelManager (WantedLevelManager.cpp, OG-121) outside WantedLevelManager.cpp. The session
// boundary (K02, world_host_boundary.h) returns it as RetailSessionBoundary::wantedWorld(), and
// RetailSessionHost (retail_session.cpp) binds its WantedLevelManager state (RetailWantedState) to
// that for all thirteen callees (OG-240). Each method and its native owner (WANTED.md "OG-219"):
//
//   raise                EventManager::raise 0x35494d (Application +0x38): the session's RetailEventManager
//   attach / detach      EventManager::attach 0x354a01 / detach with the WantedLevelManager receiver
//                        (RetailSessionHost::wantedReceiver)
//   meterSetWantedLevel  CHudManager +164 WantedMeter::setWantedLevel (inline, stores only values <= 5),
//   meterResetTimer      WantedMeter::resetTimer (inline, +80 = 0) and the +80 stores of
//   meterSetTimer        WantedLevelManager::update 0x342fc9: K11 RetailWorldHud::hud().wanted
//   inCinematic          ScriptManager::isInCinematic 0x33d04d over the session's ScriptManager +0x10
//   scriptTutorialsArmed ScriptManager +0x4e (+78): the session's K29 RetailWorldScriptManagerHost byte
//                        (OG-254; ctor 0x33cfc6 stores 1, OptionGameSettings::Notify and
//                        Preferences::LoadAndApply block 3 0x343c16 / 0x343c5c write it)
//   showWantedTutorial   MenuManager::setTutorialIds 0x2e3e8d, then StateMachine::getInstance 0x2d44c5
//                        ->pushState<GSBlockingTutorial> 0x3391f1 (RetailWorldWantedTutorial: K38 / K42)
//   playerContextWord    PlayerTest::GetPlayer 0x300dc9 +428: the session boundary's playerContext
//                        (throws before step 9 built the Player: GetPlayer is NULL)
//   recordWantedLevel    AchievementManager::recordWantedLevel 0x345989 (K13 RetailWorldAchievements)
//   recordBadgesEscaped  AchievementManager::recordBadgesEscaped 0x345a59 (K13)
//   copCountMessage      printf("%i cops: +1 foot cop\n") .. ("%i cops: -1 cop car\n") (.rodata
//                        0x4329e0 .. 0x432a28), to stdout or to the owners' sink
//
// OG-240: this host is the single implementation; the session has no RetailWantedHost of its own.
// OG-254: scriptTutorialsArmed reads the K29 ScriptManager +0x4e owner through the session binding.
//
// RetailWorldDriveWellVehicles is the production RetailTravelHooks::driveWellVehicle: the
// RetailDriveWellVehicle (retail_mission.h) over the genuine Vehicle behind a script vehicle name. The
// RetailDriveWellHost of each MissionConditionDriveWell is RetailDriveWellSlot (retail_mission.cpp),
// which reads that Vehicle and WantedLevelManager +8 (RetailWantedState::level).

#include "retail_events.h"
#include "retail_mission.h"
#include "retail_wanted.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

class RetailHudWantedMeter;
class RetailWorldAchievements;
class RetailWorldHud;
class RetailWorldSession;

// MenuManager::setTutorialIds 0x2e3e8d (MenuManager::getInstance) and
// StateMachine::getInstance()->pushState<GSBlockingTutorial>() 0x3391f1: the in-game tutorial owners
// (K38 / K42, HOST_INVENTORY.md). _processWantedLevel 0x342e05 calls them in this order.
class RetailWorldWantedTutorial {
  public:
    virtual ~RetailWorldWantedTutorial() = default;
    virtual void setTutorialIds(std::int32_t first, std::int32_t second) = 0;
    virtual void pushBlockingTutorial() = 0;
};

// The session owners the WantedLevelManager callees read (K01 / K02).
class RetailWorldWantedSession {
  public:
    virtual ~RetailWorldWantedSession() = default;
    virtual RetailEventManager &events() = 0;          // Application +0x38
    virtual RetailEventReceiver &wantedReceiver() = 0; // the WantedLevelManager singleton (IEventReceiver)
    virtual bool inCinematic() = 0;                    // ScriptManager::isInCinematic 0x33d04d
    virtual bool scriptTutorialsArmed() = 0;           // ScriptManager +0x4e (the K29 host's byte)
    virtual std::int32_t playerContext() = 0;          // PlayerTest::GetPlayer 0x300dc9 +428
};

// RetailWorldWantedSession over the production RetailWorldSession: host().events(),
// host().wantedReceiver(), host().inCinematic(), scriptManagerHost().tutorialsEnabled() (K29, OG-254) and
// boundary().playerContext(). The session is resolved
// per call (it is built after the hosts it borrows).
class RetailWorldWantedSessionBinding final : public RetailWorldWantedSession {
  public:
    explicit RetailWorldWantedSessionBinding(std::function<RetailWorldSession &()> session)
        : session(std::move(session)) {}
    RetailEventManager &events() override;
    RetailEventReceiver &wantedReceiver() override;
    bool inCinematic() override;
    bool scriptTutorialsArmed() override;
    std::int32_t playerContext() override;

  private:
    std::function<RetailWorldSession &()> session;
};

struct RetailWorldWantedOwners {
    RetailWorldWantedSession &session;     // K01 / K02
    RetailWorldHud &hud;                   // K11: CHudManager (+164 WantedMeter)
    RetailWorldAchievements &achievements; // K13: AchievementManager
    RetailWorldWantedTutorial &tutorial;   // K38 / K42
    // printf of copCountMessage (format, count); empty prints to stdout.
    std::function<void(const char *format, std::int32_t count)> print;
};

// The four printf formats of WantedLevelManager::onEvent 0x343141, by copCountMessage kind.
extern const char *const retailWantedCopCountFormats[4];

class RetailWorldWantedHost final : public RetailWantedHost {
  public:
    explicit RetailWorldWantedHost(RetailWorldWantedOwners owners) : o(std::move(owners)) {}

    void raise(std::int32_t eventId) override;
    void attach(std::int32_t eventId) override;
    void detach(std::int32_t eventId) override;
    void meterSetWantedLevel(std::uint32_t level) override;
    void meterResetTimer() override;
    void meterSetTimer(std::uint32_t timer) override;
    bool inCinematic() override;
    bool scriptTutorialsArmed() override;
    void showWantedTutorial(std::int32_t titleId, std::int32_t textId) override;
    std::int32_t playerContextWord() override;
    void recordWantedLevel(std::int32_t level) override;
    void recordBadgesEscaped(std::int32_t count) override;
    void copCountMessage(std::int32_t kind, std::int32_t count) override;

  private:
    RetailHudWantedMeter &meter();
    RetailWorldWantedOwners o;
};

// RetailTravelHooks::driveWellVehicle over the genuine Vehicle objects: `lookup` is the script vehicle
// name's Vehicle (K34, HOST_INVENTORY.md; null when the name is not a Vehicle). One
// RetailDriveWellVehicleOf adapter per Vehicle, kept for this object's lifetime (a Mission condition
// slot may read it until the Mission clears it). OG-472: a Vehicle the port destroys first must be
// release()d before it goes; a tracked one (RetailVehicle) that is not throws at the next read.
// OG-175: the one adapter owner of both production Script VM paths. The CityRender path binds the
// lookup (vulkan.cpp bindRetailScriptWorld over cityScriptRetailVehicle); the session path resolves its
// LevelObject itself and calls of() (RetailScriptFlowFacadeWorld::driveWellVehicle).
template <class Vehicle> class RetailWorldDriveWellVehicles {
  public:
    using Lookup = std::function<Vehicle *(std::string_view)>;
    explicit RetailWorldDriveWellVehicles(Lookup lookup = {}) : lookup(std::move(lookup)) {}
    RetailDriveWellVehicle *operator()(std::string_view name)
    {
        if (!lookup) throw std::logic_error("RetailWorldDriveWellVehicles: no script vehicle name lookup bound.");
        Vehicle *const vehicle = lookup(name);
        if (!vehicle) return nullptr;
        return &of(*vehicle);
    }
    // The adapter of `vehicle` (created at the first call, then the same object).
    // OG-472 review: an adapter whose tracked Vehicle was destroyed without release() (OG-486: the session's
    // GameObjectManager, which refuses to destroy a car a live condition holds outside GS3DStuff::tearDown) is
    // retired here (its slots still throw at their next read), so a new Vehicle at the same address gets a fresh
    // adapter instead of the dead one's throw.
    RetailDriveWellVehicle &of(Vehicle &vehicle)
    {
        auto &adapter = adapters[&vehicle];
        if (adapter && adapter->destroyedUnreleased()) retired.push_back(std::move(adapter));
        if (!adapter) adapter = std::make_unique<RetailDriveWellVehicleOf<Vehicle>>(vehicle);
        return *adapter;
    }
    // OG-472: the port is about to destroy `vehicle`, which the original never frees while a condition holds
    // it (RetailDriveWellVehicleOf::freeze lists the addresses). Its adapter, if any, keeps the Vehicle's last
    // state for the slots that read it and stays alive with this object; a later Vehicle at the same address
    // gets an adapter of its own. `despawned`: the original's Vehicle::disable / OnDespawn repaired the car.
    void release(const Vehicle &vehicle, bool despawned)
    {
        const auto found = adapters.find(const_cast<Vehicle *>(&vehicle));
        if (found == adapters.end()) return; // no condition or opcode 86 read this Vehicle
        found->second->freeze(despawned);
        retired.push_back(std::move(found->second));
        adapters.erase(found);
    }
    std::size_t released() const { return retired.size(); }
    // OG-486: the live adapter of `vehicle` (one that still reads it), or null; creates none.
    const RetailDriveWellVehicle *find(const Vehicle &vehicle) const
    {
        const auto found = adapters.find(const_cast<Vehicle *>(&vehicle));
        return found == adapters.end() || !found->second || found->second->destroyedUnreleased() ? nullptr
                                                                                                  : found->second.get();
    }

  private:
    Lookup lookup;
    std::map<Vehicle *, std::unique_ptr<RetailDriveWellVehicleOf<Vehicle>>> adapters;
    std::vector<std::unique_ptr<RetailDriveWellVehicleOf<Vehicle>>> retired;
};
// OG-472: the observer a vehicle world calls before it destroys a Vehicle (CityVehicleWorld::setVehicleReleased
// through cityBindVehicleReleased): release(vehicle, false). It holds the adapters weakly, so a Vehicle destroyed
// after them is not reported.
template <class Vehicle>
std::function<void(Vehicle &)> retailDriveWellReleaseObserver(std::weak_ptr<RetailWorldDriveWellVehicles<Vehicle>> adapters)
{
    return [adapters = std::move(adapters)](Vehicle &vehicle) {
        if (const auto owner = adapters.lock()) owner->release(vehicle, false);
    };
}
// Production: RetailWorldDriveWellVehicles<RetailVehicle> (retail_vehicle.h; world_host_wanted.cpp
// instantiates it over the RetailVehicle accessors). OG-175: CityRender::driveWellVehicles (vulkan.cpp)
// and RetailScriptFlowFacadeWorld::driveWell (world_host_script_flow.h) are its two instances.
