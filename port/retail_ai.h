#pragma once

// Native port of the retail AI controllers (OG-113): AIManager.cpp,
// NPCController.cpp, CivPassiveController.cpp, CivAgressiveController.cpp,
// CopController.cpp, CopVehicleController.cpp, GuardController.cpp and
// VehicleController.cpp of libsanangeles.so (every function `matched` in
// functions.tsv), plus the NPC AI operations that OG-112 left as host
// interfaces. The AI state machine is the original transition-table walk of
// NPCController::onEvent 0x34228d / VehicleController::onEvent 0x342585 over
// the ten AITransitionTables.h tables. Every callee outside these units is a
// required interface naming its original address; none has a default. See
// AI.md for the evidence.

#include "retail_events.h"
#include "retail_npc.h"
#include "retail_npc_path.h"

#include <array>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

class RetailLevelObject;
class RetailAiManager;

using RetailAiPoint = std::array<float, 3>;
using RetailAiObject = RetailLevelObject *; // LevelObject identity (NULL allowed)

class RetailAiError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// ---- AITransitionTables.h: {from, condition, to} rows. LocalTransitionList
// (words, count) where count is the number of words (three per row).
struct RetailAiTransition {
    const std::uint32_t *words;
    std::int32_t count;
};
namespace retail_ai {
extern const RetailAiTransition civPassive, npcScripted, civAgressive, gangMember, cop, swat, civVehicle, copVehicle,
    guard, scriptedVehicle;
}

// ---- Events the AI raises and receives (IEvent layout: id +4, then +8/+12).
// EvNPC 16 {state +8, npc +12}; EvNPCDeath 17 / EvNPCDespawn 18 {target +8}; EvNPCVehicle 19 {type +8,
// vehicle +12}; EvVehicleDestroyed 20 / EvVehicleDeactivated 21 {vehicle +8}; EvPlayer 22 {state +8};
// EvWantedLevelChanged 23 and 24 (no payload read by the AI). ~EvNPC D1 0x2f5159 / D0 0x2f626d (EvNPC
// then IEvent vtable stores; D0 then operator delete) are the implicit ~RetailAiEvent.
class RetailAiEvent : public RetailEvent {
  public:
    RetailAiEvent(std::int32_t id, std::int32_t value, RetailAiObject subject)
        : RetailEvent(id), eventValue(value), eventSubject(subject) {}
    std::int32_t value() const { return eventValue; }   // state / type
    RetailAiObject subject() const { return eventSubject; } // npc / vehicle / target

  private:
    std::int32_t eventValue;
    RetailAiObject eventSubject;
};

// EventManager as the AI reaches it (Application::GetInstance()->GetEventManager()).
class RetailAiEvents {
  public:
    virtual ~RetailAiEvents() = default;
    virtual void attach(std::int32_t id, RetailEventReceiver &) = 0; // EventManager::attach0x354861
    virtual void detach(std::int32_t id, RetailEventReceiver &) = 0; // EventManager::detach0x35488d
    virtual void raise(const RetailAiEvent &) = 0;                   // EventManager::raise0x35494d
    virtual RetailEventManager &manager() = 0;                       // the onEvent sender argument
};

// Production binding over the canonical RetailEventManager.
// OG-372: every AI site reads Application::GetInstance()->GetEventManager() (Application +0x38) at the call
// (AIManager() 0x340129, AIManager::clean 0x34070c / 0x340710, the controllers' attach / detach / onEvent
// senders); none stores it. The resolving constructor reads the EventManager at each call the same way, so an
// owner that outlives one EventManager (RetailWorldAi across sessions) never reaches a released one.
class RetailAiEventManagerBinding final : public RetailAiEvents {
  public:
    explicit RetailAiEventManagerBinding(RetailEventManager &m)
        : resolve([&m]() -> RetailEventManager & { return m; }) {}
    explicit RetailAiEventManagerBinding(std::function<RetailEventManager &()> applicationEvents)
        : resolve(std::move(applicationEvents)) {}
    void attach(std::int32_t id, RetailEventReceiver &r) override { resolve().attach(id, &r); }
    void detach(std::int32_t id, RetailEventReceiver &r) override { resolve().detach(id, &r); }
    void raise(const RetailAiEvent &e) override { resolve().raise(e); }
    RetailEventManager &manager() override { return resolve(); }

  private:
    std::function<RetailEventManager &()> resolve;
};

// ---- The NPC (or a vehicle's driver Character) as the controllers drive it.
// Each operation is the named original call or field access.
class RetailAiNpc {
  public:
    virtual ~RetailAiNpc() = default;
    virtual RetailAiObject object() = 0;                   // the NPC as LevelObject
    virtual std::uint32_t &flags356() = 0;                 // NPC+356
    virtual std::int32_t category428() = 0;                // NPC+428
    virtual std::uint32_t flags4() = 0;                    // LevelObject+4 (driver 0x80 test)
    virtual std::uint32_t &movementFlags() = 0;            // Character+236
    virtual RetailAiObject target() = 0;                   // Character+260
    virtual RetailAiPoint searchOrigin() = 0;              // NPC+360
    virtual std::array<float, 4> rotation372() = 0;        // NPC+372 read as a quaternion
    virtual void goToNextPoint(bool) = 0;                  // NPC::goToNextPoint0x2fe085
    virtual void wait(std::int32_t) = 0;                   // NPC::wait0x2fd735
    virtual void goToLocation(const RetailAiPoint &) = 0;  // NPC::goToLocation0x2fd479
    virtual void runToLocation(const RetailAiPoint &) = 0; // vt+0xd4 NPC::runToLocation0x2fd789
    virtual void setTarget(RetailAiObject) = 0;            // vt+0xdc NPC::SetTarget0x3009d1
    virtual void attackTarget(RetailAiObject) = 0;         // NPC::attackTarget(LevelObject*)0x2fe339
    virtual void goToVehicle(RetailAiObject vehicle, bool, bool, bool, bool) = 0; // vt+0xe0 0x2fe169
    virtual void clearOnAlert() = 0;                       // NPC::clearOnAlert0x2febc9
    virtual void freeze() = 0;                             // NPC::freeze0x2fe999
    virtual void flee(const RetailAiPoint &) = 0;          // NPC::flee0x2fea79
    virtual void goToIdle() = 0;                           // Character::goToIdle0x2f1cfd
    virtual bool canSeeLevelObject(RetailAiObject, RetailAiPoint &) = 0; // 0x317381
    virtual void setRotation(const std::array<float, 4> &) = 0; // vt+0x48 LevelObject::SetRotation
    virtual std::int32_t weaponType() = 0;                 // getWeapon()(vt+0xd8)->getWeaponType0x330355
    virtual RetailAiPoint position() = 0;                  // vt+0x30 NPC::GetPosition
    // getPhysicAttributes()(+24)->GetNextRandomPos0x31cf75(a, b, position).
    virtual RetailAiPoint nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &) = 0;
    virtual bool isEnabled() = 0;                          // LevelObject::isEnabled0x31683d
    virtual void enable() = 0;                             // vt+0x74
    virtual void disable() = 0;                            // vt+0x78
    virtual bool sceneVisible() = 0;                       // sceneNode(+16) && sceneNode->isVisible (vt+0x48)
    virtual void show() = 0;                               // Character::show0x2f4659
    virtual void getOutOfVehicle(bool, bool) = 0;          // Character::getOutOfVehicle0x2f4ead
};

// ---- The Vehicle as VehicleController / CopVehicleController drive it.
class RetailAiVehicle {
  public:
    virtual ~RetailAiVehicle() = default;
    virtual RetailAiObject object() = 0;                   // the Vehicle as LevelObject
    virtual std::int32_t kind240() = 0;                    // Vehicle+240 (AIManager::addAI switch)
    virtual std::uint32_t &flags344() = 0;                 // Vehicle+344
    virtual RetailAiObject aiTarget() = 0;                 // Vehicle+140
    virtual void setAiTarget(RetailAiObject) = 0;
    virtual float unknown188() = 0;                        // Vehicle+188
    virtual float unknown780Value() = 0;                   // *(float*)Vehicle+780
    virtual void setAiSpeed(float) = 0;                    // Vehicle+776 store
    virtual RetailAiNpc *driver() = 0;                     // Vehicle+696 (NPC*)
    virtual void setDriver(RetailAiNpc *) = 0;             // Vehicle::setDriver0x308e49
    virtual RetailAiPoint position() = 0;                  // vt+0x30 GetPosition
    virtual RetailAiPoint nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &) = 0; // +24 0x31cf75
    virtual const RetailNpcPath *pathToFollow() = 0;       // Vehicle::getPathToFollow0x307f29
    virtual void setCurrentWaypoint(std::int32_t) = 0;     // Vehicle::setCurrentWaypoint0x307f31
    virtual bool isLoopingOnPathToFollow() = 0;            // 0x307f85
    virtual void wait(std::int32_t) = 0;                   // Vehicle::wait0x307ed5
    virtual void freeze() = 0;                             // Vehicle::freeze0x307f05
    virtual void driveToLocation(const RetailAiPoint &, bool) = 0; // 0x3093f1
    virtual void flee(const RetailAiPoint &) = 0;          // Vehicle::flee0x3093c5
    virtual void clearOnAlert() = 0;                       // Vehicle::clearOnAlert0x3108d5
    virtual void stopSiren() = 0;                          // Vehicle::stopSiren0x308171
};

// ---- OG-142: binding of the canonical RetailVehicle (OG-108/109/142) as the
// vehicle controllers drive it. wait, freeze, flee, driveToLocation,
// clearOnAlert, stopSiren, the path accessors and the +140/+188/+240/+344/
// +776/+780 fields are the vehicle's own ported state. The unported callees
// stay required.
class RetailVehicle;
class RetailAiVehicleBindingHost {
  public:
    virtual ~RetailAiVehicleBindingHost() = default;
    // Vehicle+696 (the driver Character) as the controllers' NPC; NULL when none.
    virtual RetailAiNpc *driverNpc(RetailVehicle &) = 0;
    virtual void setDriver(RetailVehicle &, RetailAiNpc *) = 0; // Vehicle::setDriver0x308e49
    // getPhysicAttributes()(+24)->GetNextRandomPos0x31cf75(a, b, position).
    virtual RetailAiPoint nextRandomPos(RetailVehicle &, std::int32_t, std::int32_t, const RetailAiPoint &) = 0;
};

class RetailAiVehicleBinding final : public RetailAiVehicle {
  public:
    RetailAiVehicleBinding(RetailVehicle &, RetailAiVehicleBindingHost &);
    RetailVehicle &vehicleObject() const { return vehicle; }
    RetailAiObject object() override;
    std::int32_t kind240() override;
    std::uint32_t &flags344() override;
    RetailAiObject aiTarget() override;
    void setAiTarget(RetailAiObject) override;
    float unknown188() override;
    float unknown780Value() override;
    void setAiSpeed(float) override;
    RetailAiNpc *driver() override;
    void setDriver(RetailAiNpc *) override;
    RetailAiPoint position() override;
    RetailAiPoint nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &) override;
    const RetailNpcPath *pathToFollow() override;
    void setCurrentWaypoint(std::int32_t) override;
    bool isLoopingOnPathToFollow() override;
    void wait(std::int32_t) override;
    void freeze() override;
    void driveToLocation(const RetailAiPoint &, bool) override;
    void flee(const RetailAiPoint &) override;
    void clearOnAlert() override;
    void stopSiren() override;

  private:
    RetailVehicle &vehicle;
    RetailAiVehicleBindingHost &host;
};

// ---- Owners outside the AI units, resolved at each original call site.
class RetailAiWorld {
  public:
    virtual ~RetailAiWorld() = default;
    // PlayerTest::GetPlayer0x300dc9: the Player as LevelObject (GetPlayer()+4;
    // NULL without a player, as the original's adjusted cast).
    virtual RetailAiObject player() = 0;
    virtual std::uint32_t playerFlags240() = 0;            // PlayerTest+240
    virtual RetailAiObject playerVehicle() = 0;            // getVehicle (vt+0x1c / LevelObject vt+0xbc)
    // LevelObject vt+0x30 GetPosition of the Player or of the Player's vehicle.
    virtual RetailAiPoint objectPosition(RetailAiObject) = 0;
    virtual RetailAiObject playerUnknown312() = 0;         // PlayerTest+312
    virtual RetailAiObject playerUnknown368() = 0;         // PlayerTest+368
    virtual bool playerUnknown372() = 0;                   // PlayerTest+372 (word != 0)
    virtual std::int32_t &wantedLevel() = 0;               // WantedLevelManager::getInstance()+8
    virtual void processWantedLevel() = 0;                 // WantedLevelManager::_processWantedLevel0x342e05
    virtual std::int32_t lrand48() = 0;
    // GameObjectManager::s_gom.
    virtual RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &, std::int32_t metatype, std::int32_t flag) = 0; // 0x316331
    virtual void gomRemove(RetailAiNpc &) = 0;                       // s_gom vt+0x8 Remove
    virtual void gomAdd(RetailAiNpc &, std::int32_t) = 0;            // GameObjectManager::Add0x31502d
    // printf of AIManager::addAI's invalid-type diagnostic.
    virtual void invalidAiType(std::int32_t type) = 0;
    // Identity of a LevelObject as the AI's NPC / Vehicle (the original pointer
    // casts); NULL when the object is not one.
    virtual RetailAiNpc *npc(RetailAiObject) = 0;
    virtual RetailAiVehicle *vehicle(RetailAiObject) = 0;
};

struct RetailAiContext {
    RetailAiEvents &events;
    RetailAiWorld &world;
    RetailAiManager &manager; // AIManager::getInstance0x2dbae9
    // CopController::s_hasAttemptedArrest (.bss byte 0x4ba7fc). One per application.
    bool hasAttemptedArrest = false;
};

// ---- Controllers (IEventReceiver). Field offsets are evidence only.
class RetailNpcController : public RetailEventReceiver {
  public:
    // NPCController(state, npc, transition)0x34231d.
    RetailNpcController(RetailAiContext &, std::uint32_t state, RetailAiNpc &, const RetailAiTransition &);
    ~RetailNpcController() override = default;                     // D2 0x3424c1
    void onEvent(const RetailEvent &, RetailEventManager &) override; // 0x34228d
    virtual void switchState(std::uint32_t next, std::uint32_t condition); // vt+0xc 0x342289 (empty)
    std::uint32_t stateValue() const { return state; }
    RetailAiNpc &controlled() const { return npc; }

  protected:
    RetailAiContext &ai;
    std::uint32_t state; // +4
    RetailAiNpc &npc;    // +8
    const RetailAiTransition &transition; // +12
};

class RetailCivPassiveController final : public RetailNpcController {
  public:
    RetailCivPassiveController(RetailAiContext &, RetailAiNpc &, const RetailAiTransition &, std::uint32_t state); // 0x340c75
    ~RetailCivPassiveController() override;                                    // 0x340c35
    void onEvent(const RetailEvent &, RetailEventManager &) override;          // 0x340cd5
    void switchState(std::uint32_t, std::uint32_t) override;                   // 0x340b6d
};

class RetailCivAgressiveController final : public RetailNpcController {
  public:
    RetailCivAgressiveController(RetailAiContext &, RetailAiNpc &, std::uint32_t state); // 0x340985
    ~RetailCivAgressiveController() override;                                 // 0x340945
    void onEvent(const RetailEvent &, RetailEventManager &) override;         // 0x34084d
    void switchState(std::uint32_t, std::uint32_t) override;                  // 0x3408a9
};

class RetailCopController final : public RetailNpcController {
  public:
    RetailCopController(RetailAiContext &, RetailAiNpc &, std::uint32_t state); // 0x341305
    ~RetailCopController() override;                                           // 0x340f49
    void onEvent(const RetailEvent &, RetailEventManager &) override;          // 0x341381
    void switchState(std::uint32_t, std::uint32_t) override;                   // 0x341139
    std::uint32_t pursuitLevel() const { return unknown16; }
    bool attemptedArrest() const { return unknown20; }

  private:
    RetailAiObject playerTarget(); // the Player's vehicle while riding, else the Player
    std::uint32_t unknown16 = 0; // +16
    bool unknown20 = false;      // +20
};

class RetailGuardController final : public RetailNpcController {
  public:
    RetailGuardController(RetailAiContext &, RetailAiNpc &, std::uint32_t state); // 0x342221
    ~RetailGuardController() override;                                         // 0x341d25
    void onEvent(const RetailEvent &, RetailEventManager &) override;          // 0x341f31
    void switchState(std::uint32_t, std::uint32_t) override;                   // 0x3420cd
};

class RetailVehicleController : public RetailEventReceiver {
  public:
    // VehicleController(vehicle, transition, state)0x342819: switchState runs
    // through the vtable, so CopVehicleController's ctor reaches only the base.
    RetailVehicleController(RetailAiContext &, RetailAiVehicle &, const RetailAiTransition &, std::uint32_t state);
    ~RetailVehicleController() override;                              // 0x342a15
    void onEvent(const RetailEvent &, RetailEventManager &) override; // 0x342585
    virtual void switchState(std::uint32_t next);                     // vt+0xc 0x3426b5
    virtual RetailAiPoint getNextPoint();                             // vt+0x10 0x34264d
    virtual RetailAiPoint getNextWaypoint();                          // vt+0x14 0x342515
    std::uint32_t stateValue() const { return state; }
    RetailAiVehicle &controlled() const { return vehicle; }
    std::int32_t waypointValue() const { return waypoint; }
    const RetailNpcPath *pathValue() const { return path; }

  protected:
    // VehicleController::switchState body. Returns false when case 11 ran
    // AIManager::removeAI(vehicle), which destroyed this controller.
    bool baseSwitchState(std::uint32_t next);
    RetailAiContext &ai;
    std::uint32_t state;      // +4
    RetailAiVehicle &vehicle; // +8
    const RetailNpcPath *path = nullptr; // +12
    const RetailAiTransition &transition; // +16
    std::uint32_t unknown20 = 0;
    std::int32_t waypoint = 0; // +24
};

class RetailCopVehicleController final : public RetailVehicleController {
  public:
    RetailCopVehicleController(RetailAiContext &, RetailAiVehicle &, const RetailAiTransition &, std::uint32_t state); // 0x34185d
    ~RetailCopVehicleController() override;                           // 0x341809
    void onEvent(const RetailEvent &, RetailEventManager &) override; // 0x341a3d
    void switchState(std::uint32_t next) override;                    // 0x34171d
    std::int32_t pursuitLevel() const { return unknown28; }

  private:
    void pursue(RetailAiObject target);
    std::int32_t unknown28 = 0; // +28
};

// ---- AIManager (IEventReceiver, singleton 0x2dbae9). firstList owns the NPC
// controllers, secondList the vehicle controllers; nodes are appended.
class RetailAiManager final : public RetailEventReceiver {
  public:
    RetailAiManager(RetailAiEvents &, RetailAiWorld &); // AIManager()0x340129: attach 17, 18, 20, 21
    ~RetailAiManager() override;                         // D2 0x340639: list teardown only
    RetailAiManager(const RetailAiManager &) = delete;
    RetailAiManager &operator=(const RetailAiManager &) = delete;

    void addAI(RetailAiNpc &, std::uint32_t state);     // 0x340455
    void addAI(RetailAiVehicle &, std::uint32_t state); // 0x340305
    void removeAI(RetailAiNpc &);                       // 0x3407e5 (first match by target)
    void removeAI(RetailAiVehicle &);                   // 0x340671
    void clean();                                       // 0x3406a9
    void onEvent(const RetailEvent &, RetailEventManager &) override; // 0x340741

    const std::list<std::unique_ptr<RetailNpcController>> &npcControllers() const { return firstList; }
    const std::list<std::unique_ptr<RetailVehicleController>> &vehicleControllers() const { return secondList; }
    RetailAiContext &context() { return ai; }

  private:
    void removeNpcTarget(RetailAiObject);
    void removeVehicleTarget(RetailAiObject);
    void makeRoomForDetaches(); // OG-678: before a controller's destructor, so that its detaches cannot overflow
    RetailAiContext ai;
    std::list<std::unique_ptr<RetailNpcController>> firstList;      // +4
    std::list<std::unique_ptr<RetailVehicleController>> secondList; // +12
};

// ---- NPC AI operations that OG-112 left as RetailNpcHost interfaces.
// NPC::s_combatSXFTimer (.bss 0x4b803c, initially 0). One per application.
struct RetailAiGlobals {
    std::int32_t combatSfxTimer = 0;
};

// An NPC as NPC::clearOnAlert0x2febc9 / NPC::attackTarget(LevelObject*)0x2fe339
// reach it.
class RetailAiNpcCore {
  public:
    virtual ~RetailAiNpcCore() = default;
    virtual void setCoreTarget(RetailAiObject) = 0;     // vt+0xdc NPC::SetTarget
    virtual RetailAiObject coreTarget() = 0;            // Character+260
    virtual std::uint32_t &coreFlags356() = 0;          // NPC+356
    virtual void setAttackState452(bool) = 0;           // NPC+452 byte
    virtual void equipWeapon(bool, bool) = 0;           // NPC::equipWeapon0x2fe269
    virtual void acquireTarget() = 0;                   // NPC::acquireTarget0x2fd839
    virtual void raiseNpcEvent(std::int32_t state) = 0; // EventManager::raise(EvNPC(state, this))
};
void retailNpcClearOnAlert(RetailAiNpcCore &);                 // 0x2febc9
void retailNpcAttackTarget(RetailAiNpcCore &, RetailAiObject); // 0x2fe339

// The cop units' inlined raiseWantedLevel(manager, level): WantedLevelManager +8 below `level` takes it, then
// _processWantedLevel 0x342e05 (CopController::onEvent 0x341516, CopVehicleController::onEvent 0x341cf8).
void retailAiRaiseWantedLevel(RetailAiWorld &, std::int32_t level);
// OG-499: the EvPlayer(22, 2) (PlayerTest::shoot 0x303b6d) range test of CopController::onEvent 0x341381 and
// CopVehicleController::onEvent 0x341a3d: the player within 30 m of the unit (distance squared <= 9000000 cm^2).
bool retailCopHearsPlayerShot(RetailAiWorld &, const RetailAiPoint &unit);

// NPC::triggerCombatSFX0x2fe615 (static) owners.
class RetailAiCombatNpc {
  public:
    virtual ~RetailAiCombatNpc() = default;
    virtual std::uint32_t combatFlags356() = 0; // NPC+356
    virtual void setCombatAttackState452(bool) = 0; // NPC+452 byte
};
class RetailAiCombatSfxHost {
  public:
    virtual ~RetailAiCombatSfxHost() = default;
    virtual std::uint32_t realTime() = 0; // device->getTimer()->getRealTime()
    virtual std::int32_t sfxRand48() = 0; // lrand48
    // SoundManager: unknown140 = true; playEx(id, 0, false, 1.0f, 0, true, 1.0f, 0); unknown140 = false.
    virtual void playSound(std::int32_t id) = 0;
    // GameObjectManager::GetFirst(0) .. next(+12): the objects whose
    // LevelObject::s_type[objectType] is 5, in list order.
    virtual std::vector<RetailAiCombatNpc *> category5Objects() = 0;
};
void retailNpcTriggerCombatSFX(RetailAiGlobals &, RetailAiCombatSfxHost &, std::int32_t type); // 0x2fe615

// NPC::_detect0x2ff181 owners: the detecting NPC and the objects it reads.
class RetailAiDetectNpc {
  public:
    virtual ~RetailAiDetectNpc() = default;
    virtual std::uint32_t &detectFlags356() = 0;        // NPC+356
    virtual RetailAiObject detectTarget() = 0;          // Character+260
    virtual void storeDetectTarget(RetailAiObject) = 0; // raw +260 store (no SetTarget)
    virtual bool hasSceneNode() = 0;                    // LevelObject+16 != NULL
    virtual float searchRadiusSquared() = 0;            // NPC+388
    virtual std::int32_t detectCategory428() = 0;       // NPC+428
    virtual RetailAiPoint detectPosition() = 0;         // vt+0x30 GetPosition
    virtual RetailAiPoint front() = 0;                  // vt+0x3c GetFront
    virtual bool detectCanSee(RetailAiObject, RetailAiPoint &) = 0; // LevelObject::canSeeLevelObject0x317381
    virtual void arrest() = 0;                          // NPC::_arrest0x2fd6c1
    virtual void raiseDetectEvent(std::int32_t state) = 0; // EvNPC(state, this)
};
class RetailAiDetectHost {
  public:
    virtual ~RetailAiDetectHost() = default;
    virtual bool inCinematic() = 0;                          // ScriptManager::isInCinematic0x33d04d
    virtual bool objectHasSceneNode(RetailAiObject) = 0;     // +16 != NULL
    virtual std::int32_t objectCategory(RetailAiObject) = 0; // LevelObject::s_type[objectType (+36)]
    virtual std::uint32_t objectMovementFlags(RetailAiObject) = 0; // Character+236
    virtual RetailAiObject objectVehicle(RetailAiObject) = 0; // vt+0xbc Character::getVehicle
    virtual RetailAiPoint objectPosition(RetailAiObject) = 0; // vt+0x30 GetPosition
    virtual RetailAiObject detectPlayer() = 0;               // GetPlayer() as LevelObject (+4), NULL without one
    virtual std::uint32_t detectPlayerFlags240() = 0;        // PlayerTest+240
};
void retailNpcDetect(RetailAiDetectNpc &, RetailAiDetectHost &); // NPC::_detect0x2ff181

// ---- Binding of the canonical RetailNpc (OG-112) as the controllers drive it.
// equipWeapon, acquireTarget, freeze, flee and _arrest run the OG-143 ports
// over the NPC's combat context; goToIdle is RetailCharacter::goToIdle (OG-111).
// The remaining unported NPC / Character / LevelObject operations stay required.
class RetailAiNpcBindingHost {
  public:
    virtual ~RetailAiNpcBindingHost() = default;
    // The Vehicle a LevelObject identity designates, as the NPC's vehicle (OG-108).
    virtual std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailAiObject) = 0;
    // The NPC's combat context (its RetailNpcCombatBinding and the world, OG-143).
    virtual RetailNpcCombatContext combat(RetailNpc &) = 0;
    virtual bool canSeeLevelObject(RetailNpc &, RetailAiObject, RetailAiPoint &) = 0; // 0x317381
    virtual RetailAiPoint nextRandomPos(RetailNpc &, std::int32_t, std::int32_t, const RetailAiPoint &) = 0; // 0x31cf75
    virtual bool sceneVisible(RetailNpc &) = 0;                                // sceneNode->isVisible
    virtual void show(RetailNpc &) = 0;                                        // Character::show0x2f4659
    virtual void getOutOfVehicle(RetailNpc &, bool, bool) = 0;                 // Character::getOutOfVehicle0x2f4ead
    virtual void raiseNpcEvent(std::int32_t state, RetailNpc &) = 0;           // EvNPC(state, npc)
};

class RetailAiNpcBinding final : public RetailAiNpc,
                                 public RetailAiNpcCore,
                                 public RetailAiCombatNpc,
                                 public RetailAiDetectNpc {
  public:
    RetailAiNpcBinding(RetailNpc &, RetailAiNpcBindingHost &);
    RetailNpc &npcObject() const { return npc; }
    // RetailAiNpc
    RetailAiObject object() override;
    std::uint32_t &flags356() override;
    std::int32_t category428() override;
    std::uint32_t flags4() override;
    std::uint32_t &movementFlags() override;
    RetailAiObject target() override;
    RetailAiPoint searchOrigin() override;
    std::array<float, 4> rotation372() override;
    void goToNextPoint(bool) override;
    void wait(std::int32_t) override;
    void goToLocation(const RetailAiPoint &) override;
    void runToLocation(const RetailAiPoint &) override;
    void setTarget(RetailAiObject) override;
    void attackTarget(RetailAiObject) override; // retailNpcAttackTarget
    void goToVehicle(RetailAiObject, bool, bool, bool, bool) override;
    void clearOnAlert() override;               // retailNpcClearOnAlert
    void freeze() override;
    void flee(const RetailAiPoint &) override;
    void goToIdle() override;
    bool canSeeLevelObject(RetailAiObject, RetailAiPoint &) override;
    void setRotation(const std::array<float, 4> &) override;
    std::int32_t weaponType() override;
    RetailAiPoint position() override;
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &) override;
    bool isEnabled() override;
    void enable() override;
    void disable() override;
    bool sceneVisible() override;
    void show() override;
    void getOutOfVehicle(bool, bool) override;
    // RetailAiNpcCore
    void setCoreTarget(RetailAiObject o) override { setTarget(o); }
    RetailAiObject coreTarget() override { return target(); }
    std::uint32_t &coreFlags356() override { return flags356(); }
    void setAttackState452(bool) override;
    void equipWeapon(bool, bool) override;
    void acquireTarget() override;
    void raiseNpcEvent(std::int32_t state) override;
    // RetailAiCombatNpc
    std::uint32_t combatFlags356() override { return flags356(); }
    void setCombatAttackState452(bool v) override { setAttackState452(v); }
    // RetailAiDetectNpc
    std::uint32_t &detectFlags356() override { return flags356(); }
    RetailAiObject detectTarget() override { return target(); }
    void storeDetectTarget(RetailAiObject) override;
    bool hasSceneNode() override;
    float searchRadiusSquared() override;
    std::int32_t detectCategory428() override { return category428(); }
    RetailAiPoint detectPosition() override { return position(); }
    RetailAiPoint front() override;
    bool detectCanSee(RetailAiObject o, RetailAiPoint &p) override { return canSeeLevelObject(o, p); }
    void arrest() override;
    void raiseDetectEvent(std::int32_t state) override { raiseNpcEvent(state); }

  private:
    RetailNpc &npc;
    RetailAiNpcBindingHost &host;
};

// RetailNpcHost with its OG-113 AI methods bound: _detect 0x2ff181,
// attackTarget(LevelObject*) 0x2fe339, triggerCombatSFX 0x2fe615 and
// AIManager::removeAI(NPC*) 0x3407e5; and its OG-143 combat methods bound:
// NPC::attackTarget() 0x2ff5d1, isTargetInRange 0x2f3d41, switchAnimation
// 0x2f6af1, goToCombatIdle 0x2f2581 and NPC::die 0x2ff01d.
// OG-280: the manager is AIManager::getInstance 0x2dbae9, called where NPC::clean calls it (removeAI):
// the original builds its function-static `aim` at the first getInstance, so the host resolves it per
// call rather than at construction.
class RetailAiBoundNpcHost : public RetailNpcHost {
  public:
    RetailAiBoundNpcHost(std::function<RetailAiManager &()> manager, RetailAiGlobals &, RetailAiCombatSfxHost &,
                         RetailAiDetectHost &);
    // The controller-facing binding of an NPC (owned by the world).
    virtual RetailAiNpcBinding &aiBinding(RetailNpc &) = 0;
    // The NPC's combat context (its RetailNpcCombatBinding and the world).
    virtual RetailNpcCombatContext combat(RetailNpc &) = 0;
    void detect(RetailNpc &) final;
    void attackTarget(RetailNpc &, const std::shared_ptr<RetailTargetEntity> &) final;
    void triggerCombatSFX(std::int32_t type) final;
    void removeAI(RetailNpc &) final;
    bool attackCurrentTarget(RetailNpc &) final;                 // 0x2ff5d1
    bool isTargetInRange(RetailNpc &, float range, float cone) final; // 0x2f3d41
    void switchAnimation(RetailNpc &) final;                     // 0x2f6af1
    void goToCombatIdle(RetailNpc &) final;                      // 0x2f2581
    void die(RetailNpc &, bool animate) final;                   // 0x2ff01d

  private:
    std::function<RetailAiManager &()> aiManager; // AIManager::getInstance 0x2dbae9
    RetailAiGlobals &aiGlobals;
    RetailAiCombatSfxHost &sfx;
    RetailAiDetectHost &detection;
};
