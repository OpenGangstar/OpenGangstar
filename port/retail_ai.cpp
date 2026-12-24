// Native port of the retail AI controllers (OG-113). See retail_ai.h and AI.md.
#include "retail_ai.h"

#include "retail_vehicle.h"
#include "retail_weapon.h"

#include <cmath>
#include <iterator>
#include <utility>

namespace {
// AITransitionTables.h (retail .rodata copies, identical in every unit).
const std::uint32_t civPassiveWords[75] = {
    0, 6, 5, 0, 7, 5, 0, 9, 5, 0, 8, 5, 0, 2, 4, 0, 3, 4, 0, 21, 5, 1, 1, 1, 1, 6, 5, 1, 7, 5, 1, 9, 5, 1, 8, 5,
    1, 2, 4, 1, 3, 4, 1, 21, 5, 4, 9, 5, 4, 8, 5, 4, 4, 5, 4, 21, 5, 6, 1, 8, 8, 11, 1, 5, 13, 1, 5, 21, 5, 5, 9, 5,
    9, 22, 5};
const std::uint32_t scriptedNpcWords[12] = {1, 1, 1, 1, 21, 1, 8, 11, 8, 8, 12, 8};
const std::uint32_t civAggressiveWords[57] = {
    0, 6, 0, 0, 7, 0, 0, 9, 8, 0, 8, 6, 0, 21, 8, 1, 1, 1, 1, 6, 2, 1, 7, 2, 1, 9, 8, 1, 8, 6, 1, 21, 8, 2, 5, 1,
    6, 1, 8, 6, 21, 6, 8, 11, 8, 8, 12, 8, 8, 21, 8, 8, 13, 1, 9, 22, 8};
const std::uint32_t gangMemberWords[3] = {1, 1, 1};
const std::uint32_t copWords[78] = {
    0, 6, 8, 0, 7, 8, 0, 9, 8, 0, 8, 8, 0, 2, 8, 0, 3, 8, 0, 18, 8, 0, 21, 8, 1, 1, 1, 1, 6, 8, 1, 7, 8, 1, 9, 8,
    1, 8, 8, 1, 2, 8, 1, 3, 8, 1, 18, 8, 1, 21, 8, 8, 11, 1, 8, 19, 10, 8, 21, 8, 8, 18, 8, 10, 1, 2, 10, 18, 8, 2, 18, 8,
    2, 5, 1, 9, 22, 8};
const std::uint32_t swatWords[3] = {1, 1, 1};
const std::uint32_t civVehicleWords[36] = {0, 3, 5, 0, 9, 5, 0, 7, 5, 0, 6, 5, 0, 10, 4, 1, 1, 1,
                                           1, 3, 5, 1, 9, 5, 1, 7, 5, 1, 6, 5, 1, 10, 4, 5, 13, 1};
const std::uint32_t copVehicleWords[45] = {1, 1, 1, 1, 21, 8, 1, 9, 8, 1, 7, 8, 1, 6, 8, 1, 10, 8, 1, 18, 8, 8, 19, 10,
                                           8, 24, 4, 4, 25, 8, 4, 19, 2, 10, 18, 8, 10, 1, 2, 2, 18, 8, 2, 5, 1};
const std::uint32_t guardWords[42] = {3, 18, 8, 3, 9, 8, 8, 11, 1, 8, 19, 10, 8, 26, 2, 10, 18, 8, 10, 1, 2,
                                      10, 9, 8, 2, 5, 1, 2, 18, 8, 2, 9, 8, 1, 18, 8, 1, 1, 3, 1, 9, 8};
const std::uint32_t scriptedVehicleWords[21] = {1, 1, 1, 1, 10, 1, 8, 1, 8, 8, 24, 4, 4, 25, 8, 4, 23, 11, 11, 16, 8};

const RetailAiEvent &aiEvent(const RetailEvent &event)
{
    // Every event the AI receivers attach to is an AI event (ids 16..24).
    const auto *e = dynamic_cast<const RetailAiEvent *>(&event);
    if (!e)
        throw RetailAiError("AI receiver got an event without the AI event layout.");
    return *e;
}

// EvWantedLevelChanged (id 23), constructed by AIManager::addAI for cops.
RetailAiEvent wantedLevelChanged() { return RetailAiEvent(23, 0, nullptr); }

// (player->flags240 & 0x400) && player->getVehicle(): the Player is riding.
bool playerRiding(RetailAiWorld &world) { return (world.playerFlags240() & 0x400u) && world.playerVehicle(); }

RetailAiObject ridingTarget(RetailAiWorld &world) { return playerRiding(world) ? world.playerVehicle() : world.player(); }

float distanceSquared(const RetailAiPoint &a, const RetailAiPoint &b)
{
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

void raiseWantedLevel(RetailAiWorld &world, std::int32_t level) { retailAiRaiseWantedLevel(world, level); }

std::uint32_t walkTransition(const RetailAiTransition &t, std::uint32_t state, std::uint32_t condition, bool &found)
{
    for (std::int32_t i = 0; i < t.count; i += 3) {
        if (t.words[i] == state && t.words[i + 1] == condition) {
            found = true;
            return t.words[i + 2];
        }
    }
    found = false;
    return 0;
}
} // namespace

// Inlined raiseWantedLevel(manager, 1) of the cop units (CopController::onEvent 0x34150a..0x341516,
// CopVehicleController::onEvent 0x341cf8): +8 below the level takes it, then _processWantedLevel 0x342e05.
void retailAiRaiseWantedLevel(RetailAiWorld &world, std::int32_t level)
{
    auto &wanted = world.wantedLevel();
    if (wanted < level) {
        wanted = level;
        world.processWantedLevel();
    }
}

// OG-499: the EvPlayer(22, 2) range test of CopController::onEvent 0x341381 (fcmple at 0x3414c4) and
// CopVehicleController::onEvent 0x341a3d: |GetPlayer() position - the unit's position|^2 <= 9000000 (literal
// 0x4b095440: 30 m), GetPlayer()->GetPosition (vt+0x30) read through the world.
bool retailCopHearsPlayerShot(RetailAiWorld &world, const RetailAiPoint &unit)
{
    return distanceSquared(world.objectPosition(world.player()), unit) <= 9000000.0f;
}

namespace retail_ai {
const RetailAiTransition civPassive{civPassiveWords, 75}, npcScripted{scriptedNpcWords, 12},
    civAgressive{civAggressiveWords, 57}, gangMember{gangMemberWords, 3}, cop{copWords, 78}, swat{swatWords, 3},
    civVehicle{civVehicleWords, 36}, copVehicle{copVehicleWords, 45}, guard{guardWords, 42},
    scriptedVehicle{scriptedVehicleWords, 21};
}

// ---------------------------------------------------------------- NPCController
RetailNpcController::RetailNpcController(RetailAiContext &context, std::uint32_t initial, RetailAiNpc &controlled,
                                         const RetailAiTransition &rules)
    : ai(context), state(initial), npc(controlled), transition(rules)
{
}

void RetailNpcController::switchState(std::uint32_t, std::uint32_t) {}

void RetailNpcController::onEvent(const RetailEvent &event, RetailEventManager &)
{
    if (event.eventId() != 16)
        return;
    const auto &request = aiEvent(event);
    if (request.subject() != npc.object())
        return;
    const auto condition = static_cast<std::uint32_t>(request.value());
    bool found = false;
    const auto to = walkTransition(transition, state, condition, found);
    if (found)
        switchState(to, condition); // vt+0xc
}

// ---------------------------------------------------------------- CivPassiveController
RetailCivPassiveController::RetailCivPassiveController(RetailAiContext &context, RetailAiNpc &value,
                                                       const RetailAiTransition &rules, std::uint32_t initial)
    : RetailNpcController(context, initial, value, rules)
{
    if (initial == 1)
        npc.goToNextPoint(false);
    ai.events.attach(16, *this);
    ai.events.attach(22, *this);
}

RetailCivPassiveController::~RetailCivPassiveController()
{
    ai.events.detach(16, *this);
    ai.events.detach(22, *this);
}

void RetailCivPassiveController::switchState(std::uint32_t next, std::uint32_t condition)
{
    switch (next) {
    case 1:
        npc.goToNextPoint(condition == 21);
        break;
    case 2:
        npc.wait(2);
        break;
    case 4:
        npc.freeze();
        break;
    case 5:
        npc.flee(npc.nextRandomPos(0, 0, npc.position()));
        break;
    }
    state = next;
}

void RetailCivPassiveController::onEvent(const RetailEvent &event, RetailEventManager &sender)
{
    RetailNpcController::onEvent(event, sender);
    if (event.eventId() != 22)
        return;
    auto &world = ai.world;
    switch (aiEvent(event).value()) {
    case 9:
        if (state == 8 && world.player() == npc.target())
            npc.setTarget(world.playerVehicle());
        break;
    case 10:
        if (state == 8 && npc.target() == world.playerVehicle())
            npc.setTarget(world.player());
        break;
    }
}

// ---------------------------------------------------------------- CivAgressiveController
RetailCivAgressiveController::RetailCivAgressiveController(RetailAiContext &context, RetailAiNpc &value,
                                                           std::uint32_t initial)
    : RetailNpcController(context, initial, value, retail_ai::civAgressive)
{
    if (initial == 1)
        npc.goToNextPoint(false);
    ai.events.attach(16, *this);
    ai.events.attach(22, *this);
}

RetailCivAgressiveController::~RetailCivAgressiveController()
{
    ai.events.detach(16, *this);
    ai.events.detach(22, *this);
}

void RetailCivAgressiveController::switchState(std::uint32_t next, std::uint32_t)
{
    switch (next) {
    case 1:
        npc.goToNextPoint(false);
        break;
    case 2:
        npc.wait(2);
        break;
    case 6:
        npc.attackTarget(ai.world.player());
        break;
    case 8:
        npc.attackTarget(npc.target());
        break;
    }
    state = next;
}

void RetailCivAgressiveController::onEvent(const RetailEvent &event, RetailEventManager &manager)
{
    RetailNpcController::onEvent(event, manager);
    if (event.eventId() != 22)
        return;
    switch (aiEvent(event).value()) {
    case 9:
        npc.setTarget(ai.world.playerVehicle());
        break;
    case 10:
        npc.setTarget(ai.world.player());
        break;
    }
}

// ---------------------------------------------------------------- CopController
RetailCopController::RetailCopController(RetailAiContext &context, RetailAiNpc &value, std::uint32_t initial)
    : RetailNpcController(context, initial, value, retail_ai::cop)
{
    RetailCopController::switchState(initial, 0);
    ai.events.attach(16, *this);
    ai.events.attach(23, *this);
    ai.events.attach(24, *this);
    ai.events.attach(22, *this);
}

RetailCopController::~RetailCopController()
{
    if (unknown20)
        ai.hasAttemptedArrest = false;
    ai.events.detach(16, *this);
    ai.events.detach(23, *this);
    ai.events.detach(24, *this);
    ai.events.detach(22, *this);
}

RetailAiObject RetailCopController::playerTarget() { return ridingTarget(ai.world); }

void RetailCopController::switchState(std::uint32_t next, std::uint32_t condition)
{
    auto &world = ai.world;
    switch (next) {
    case 1:
        npc.goToNextPoint(false);
        break;
    case 2:
        npc.wait(5);
        break;
    case 6:
        npc.goToLocation(world.objectPosition(world.player()));
        break;
    case 10:
        npc.flags356() &= ~0x40u;
        npc.runToLocation(world.objectPosition(world.player()));
        break;
    case 8: {
        RetailAiObject target = world.player();
        if (playerRiding(world))
            target = world.playerVehicle();
        if (condition == 21) {
            if (npc.target() == world.playerVehicle()) {
                ai.events.raise(RetailAiEvent(22, 4, nullptr)); // EvPlayer(4)
            } else {
                switchState(1, 21); // vt+0xc
                return;
            }
        }
        npc.setTarget(target);
        npc.flags356() |= 0x180u;
        if (world.wantedLevel() <= 1)
            npc.flags356() |= 0x40000u;
        else
            npc.flags356() &= ~0x40000u;
        if (world.playerVehicle() == target && !ai.hasAttemptedArrest) {
            ai.hasAttemptedArrest = true;
            unknown20 = true;
            npc.goToVehicle(world.playerVehicle(), true, true, false, true);
        } else {
            npc.attackTarget(target);
        }
        break;
    }
    }
    state = next;
}

void RetailCopController::onEvent(const RetailEvent &event, RetailEventManager &manager)
{
    RetailNpcController::onEvent(event, manager);
    auto &world = ai.world;
    const std::int32_t wanted = world.wantedLevel();
    auto pursue = [&](RetailAiObject target, bool aggressive) {
        npc.setTarget(target);
        npc.flags356() |= 0x80u;
        if (aggressive)
            npc.flags356() |= 0x100u;
    };
    switch (event.eventId()) {
    case 16: {
        const auto &change = aiEvent(event);
        if (change.subject() != npc.object())
            break;
        switch (change.value()) {
        case 5:
            if (state == 1) {
                if (unknown16)
                    pursue(world.player(), false);
                npc.flags356() &= ~0x10000u;
            }
            [[fallthrough]];
        case 21:
            if (wanted)
                npc.setTarget(ridingTarget(world));
            break;
        }
        break;
    }
    case 22:
        switch (aiEvent(event).value()) {
        case 2:
            if (retailCopHearsPlayerShot(world, npc.position())) {
                npc.attackTarget(ridingTarget(world));
                raiseWantedLevel(world, 1);
            }
            break;
        case 9:
            if (wanted > 0) {
                npc.setTarget(world.playerVehicle());
                if (!ai.hasAttemptedArrest && state == 8) {
                    ai.hasAttemptedArrest = true;
                    unknown20 = true;
                    npc.goToVehicle(world.playerVehicle(), true, true, false, true);
                }
            }
            break;
        case 10:
            if (wanted > 0) {
                npc.clearOnAlert();
                npc.flags356() = 0;
                npc.movementFlags() = 0;
                pursue(world.player(), true);
                if (unknown20) {
                    unknown20 = false;
                    ai.hasAttemptedArrest = false;
                }
            }
            break;
        case 11:
            unknown16 = 0;
            npc.clearOnAlert();
            switchState(1, 14);
            break;
        }
        break;
    case 23:
        unknown16 = wanted > 0 ? static_cast<std::uint32_t>(wanted > 2 ? 3 : wanted) : 0u;
        if (wanted > 0) {
            pursue(ridingTarget(world), wanted > 2);
            break;
        }
        [[fallthrough]];
    case 24:
        unknown16 = 0;
        npc.clearOnAlert();
        switchState(1, 19);
        break;
    }
}

// ---------------------------------------------------------------- GuardController
RetailGuardController::RetailGuardController(RetailAiContext &context, RetailAiNpc &value, std::uint32_t initial)
    : RetailNpcController(context, initial, value, retail_ai::guard)
{
    npc.flags356() &= ~0x40000u;
    ai.events.attach(16, *this);
    ai.events.attach(22, *this);
    RetailGuardController::switchState(3, 19);
}

RetailGuardController::~RetailGuardController()
{
    ai.events.detach(16, *this);
    ai.events.detach(22, *this);
}

void RetailGuardController::switchState(std::uint32_t next, std::uint32_t)
{
    auto &world = ai.world;
    switch (next) {
    case 1:
        npc.runToLocation(npc.searchOrigin());
        npc.flags356() |= 0x80000u;
        break;
    case 2:
        npc.wait(5);
        break;
    case 3:
        npc.clearOnAlert();
        npc.goToIdle();
        npc.setTarget(ridingTarget(world));
        npc.flags356() |= 0x80u;
        break;
    case 8:
        npc.attackTarget(npc.target());
        break;
    case 10:
        npc.flags356() &= ~0x40u;
        if (npc.weaponType() != 8)
            npc.runToLocation(world.objectPosition(ridingTarget(world)));
        break;
    }
    state = next;
}

void RetailGuardController::onEvent(const RetailEvent &event, RetailEventManager &manager)
{
    RetailNpcController::onEvent(event, manager);
    auto &world = ai.world;
    const auto &e = aiEvent(event);
    if (event.eventId() == 22) {
        const std::int32_t playerState = e.value();
        if (playerState == 9 || playerState == 10) {
            RetailAiPoint point{0, 0, 0};
            // OG-704 (deviation, AI.md): getVehicle 0x301231 answers NULL when the Player leaves a car in a cinematic, and
            // the original's canSeeLevelObject(NULL) then reads address 0. A guard gets there when he pulls the Player out
            // of the car and a cinematic starts in the middle of it (script 3). Here he looks for the Player instead, who is
            // still at the car.
            const auto car = world.playerVehicle();
            const bool seen = npc.canSeeLevelObject(car ? car : world.player(), point);
            npc.setTarget(playerState == 9 ? car : world.player());
            if (seen) {
                npc.flags356() |= 128u;
            } else {
                npc.flags356() |= 384u;
                switchState(3, 19); // vt+0xc
            }
        }
    }
    // The original reads EvNPC's npc (+12) and state (+8) of every event it
    // receives; an EvPlayer has no subject.
    if (e.subject() == npc.object()) {
        switch (e.value()) {
        case 5:
            if (state == 1)
                npc.flags356() &= ~0x10000u;
            break;
        case 21:
            npc.setTarget(ridingTarget(world));
            break;
        case 1:
            if (state == 1) {
                npc.setRotation(npc.rotation372());
                npc.flags356() &= ~0x80000u;
            }
            break;
        }
    }
}

// ---------------------------------------------------------------- VehicleController
RetailVehicleController::RetailVehicleController(RetailAiContext &context, RetailAiVehicle &value,
                                                 const RetailAiTransition &rules, std::uint32_t initial)
    : ai(context), state(initial), vehicle(value), transition(rules)
{
    baseSwitchState(initial); // direct call at 0x34283c
    ai.events.attach(19, *this);
    ai.events.attach(22, *this);
}

RetailVehicleController::~RetailVehicleController()
{
    ai.events.detach(19, *this);
    ai.events.detach(22, *this);
}

RetailAiPoint RetailVehicleController::getNextWaypoint()
{
    RetailAiPoint position{0, 0, 0};
    if (path && waypoint < path->getSize()) {
        path->getWaypoint(waypoint++, position);
        if (vehicle.isLoopingOnPathToFollow())
            waypoint %= path->getSize();
    }
    return position;
}

RetailAiPoint RetailVehicleController::getNextPoint()
{
    const RetailNpcPath *nextPath = vehicle.pathToFollow();
    if (!nextPath || nextPath != path) {
        waypoint = 0;
        path = nextPath;
    }
    if (path) {
        vehicle.setCurrentWaypoint(waypoint);
        if (waypoint < path->getSize())
            return getNextWaypoint(); // vt+0x14
    }
    return vehicle.nextRandomPos(0, 1, vehicle.position());
}

void RetailVehicleController::switchState(std::uint32_t next) { baseSwitchState(next); }

bool RetailVehicleController::baseSwitchState(std::uint32_t next)
{
    switch (next) {
    case 8:
        vehicle.flags344() &= ~128u;
        break;
    case 11: {
        RetailAiNpc *driver = vehicle.driver();
        if (!driver)
            break;
        if (!driver->isEnabled()) {
            driver->enable();
            const std::int32_t category = driver->category428();
            if (category != -1 && category != 6)
                ai.manager.addAI(*driver, 0);
        } else if (!driver->sceneVisible()) {
            driver->show();
            ai.world.gomRemove(*driver);
            ai.world.gomAdd(*driver, 0);
        }
        if (vehicle.flags344() & 4096u) {
            driver->getOutOfVehicle(true, true);
            driver->setTarget(vehicle.aiTarget());
        } else {
            driver->getOutOfVehicle(true, false);
        }
        // Destroys this controller when it is listed; nothing of it is touched after.
        RetailAiVehicle &controlledVehicle = vehicle;
        RetailAiManager &manager = ai.manager;
        manager.removeAI(controlledVehicle);
        return false;
    }
    case 1:
        vehicle.driveToLocation(getNextPoint(), false); // vt+0x10
        break;
    case 2:
        vehicle.wait(2);
        break;
    case 4:
        vehicle.freeze();
        break;
    case 5: {
        const RetailAiPoint position = vehicle.position();
        vehicle.flee(vehicle.nextRandomPos(0, 1, position));
        break;
    }
    }
    state = next;
    return true;
}

void RetailVehicleController::onEvent(const RetailEvent &event, RetailEventManager &)
{
    auto &world = ai.world;
    switch (event.eventId()) {
    case 19: {
        const auto &change = aiEvent(event);
        if (change.subject() == vehicle.object()) {
            bool found = false;
            const auto to = walkTransition(transition, state, static_cast<std::uint32_t>(change.value()), found);
            if (found)
                switchState(to); // vt+0xc
        }
        break;
    }
    case 22:
        switch (aiEvent(event).value()) {
        case 9:
            if (state == 8 && world.player() == vehicle.aiTarget())
                vehicle.setAiTarget(world.playerVehicle());
            break;
        case 10:
            if (state == 8 && vehicle.aiTarget() == world.playerVehicle())
                vehicle.setAiTarget(world.player());
            break;
        }
        break;
    }
}

// ---------------------------------------------------------------- CopVehicleController
RetailCopVehicleController::RetailCopVehicleController(RetailAiContext &context, RetailAiVehicle &value,
                                                       const RetailAiTransition &rules, std::uint32_t initial)
    : RetailVehicleController(context, value, rules, initial)
{
    ai.events.attach(16, *this);
    ai.events.attach(23, *this);
    ai.events.attach(24, *this);
    ai.events.attach(22, *this);
}

RetailCopVehicleController::~RetailCopVehicleController()
{
    ai.events.detach(16, *this);
    ai.events.detach(23, *this);
    ai.events.detach(24, *this);
    ai.events.detach(22, *this);
}

void RetailCopVehicleController::switchState(std::uint32_t next)
{
    if (!baseSwitchState(next))
        return; // case 11 has no cop arm; the controller is gone.
    switch (next) {
    case 2:
        vehicle.wait(5);
        break;
    case 4:
        vehicle.freeze();
        break;
    case 8:
        vehicle.flags344() &= ~0x100u;
        vehicle.flags344() &= ~0x80u;
        if (vehicle.aiTarget()) {
            vehicle.setAiSpeed(vehicle.unknown188());
            vehicle.flags344() |= 0x1000u;
        }
        break;
    case 10:
        vehicle.driveToLocation(ai.world.objectPosition(ai.world.player()), true);
        break;
    }
}

void RetailCopVehicleController::pursue(RetailAiObject target)
{
    vehicle.setAiTarget(target);
    vehicle.flags344() |= 0x2000u;
    const std::uint32_t mask = (ai.world.lrand48() & 1) ? 0x200000u : 0x100000u;
    vehicle.flags344() |= mask;
}

void RetailCopVehicleController::onEvent(const RetailEvent &event, RetailEventManager &manager)
{
    RetailVehicleController::onEvent(event, manager);
    auto &world = ai.world;
    const std::int32_t wanted = world.wantedLevel();
    switch (event.eventId()) {
    case 23:
        unknown28 = wanted > 0 ? (wanted > 2 ? 3 : wanted) : 0;
        if (wanted > 0) {
            pursue(ridingTarget(world));
            break;
        }
        [[fallthrough]];
    case 24:
        unknown28 = 0;
        vehicle.clearOnAlert();
        switchState(1); // vt+0xc
        break;
    case 19: {
        const auto &change = aiEvent(event);
        if (change.subject() != vehicle.object())
            break;
        switch (change.value()) {
        case 5:
            if (state == 1) {
                vehicle.stopSiren();
                vehicle.setAiSpeed(vehicle.unknown780Value());
                vehicle.flags344() &= ~0x5000u;
            }
            break;
        case 23: {
            RetailAiObject last = world.playerUnknown312() ? world.playerUnknown312() : world.playerUnknown368();
            if (last == vehicle.object() && world.playerUnknown372())
                break;
            RetailAiNpc *driver = vehicle.driver();
            if (driver && !(driver->flags4() & 0x80u)) {
                driver->disable();
                vehicle.setDriver(nullptr);
            }
            RetailAiNpc *spawned = world.spawnNpcInVehicle(vehicle, 48, -1);
            if (!spawned)
                throw RetailAiError("spawnNPCInVehicle returned NULL; the original dereferences it.");
            spawned->getOutOfVehicle(true, false);
            vehicle.clearOnAlert();
            vehicle.flags344() = 0;
            ai.events.raise(RetailAiEvent(21, 0, vehicle.object())); // EvVehicleDeactivated
            break;
        }
        }
        break;
    }
    case 22:
        switch (aiEvent(event).value()) {
        case 2:
            if (retailCopHearsPlayerShot(world, vehicle.position())) {
                raiseWantedLevel(world, 1);
                if (vehicle.aiTarget()) {
                    vehicle.setAiSpeed(vehicle.unknown188());
                    vehicle.flags344() |= 0x1000u;
                }
            }
            break;
        case 9:
            if (wanted > 0)
                vehicle.setAiTarget(world.playerVehicle());
            break;
        case 10:
            if (wanted > 0)
                vehicle.setAiTarget(world.player());
            break;
        case 11:
            unknown28 = 0;
            vehicle.clearOnAlert();
            switchState(1);
            break;
        }
        break;
    }
}

// ---------------------------------------------------------------- AIManager
RetailAiManager::RetailAiManager(RetailAiEvents &events, RetailAiWorld &world) : ai{events, world, *this}
{
    events.attach(17, *this);
    events.attach(18, *this);
    events.attach(20, *this);
    events.attach(21, *this);
}

RetailAiManager::~RetailAiManager()
{
    // D2 0x340639 clears secondList then firstList with _List_base::clear,
    // freeing the nodes only: the controllers are not destroyed (they stay
    // attached), and the manager does not detach itself.
    for (auto &c : secondList)
        static_cast<void>(c.release());
    for (auto &c : firstList)
        static_cast<void>(c.release());
}

void RetailAiManager::addAI(RetailAiVehicle &vehicle, std::uint32_t initial)
{
    switch (vehicle.kind240()) {
    case 3: {
        auto cop = std::make_unique<RetailCopVehicleController>(ai, vehicle, retail_ai::copVehicle,
                                                                initial == 0 ? 1u : initial);
        cop->onEvent(wantedLevelChanged(), ai.events.manager());
        secondList.push_back(std::move(cop));
        break;
    }
    case 0:
        secondList.push_back(std::make_unique<RetailVehicleController>(ai, vehicle, retail_ai::civVehicle,
                                                                       initial == 0 ? 1u : initial));
        break;
    case 6:
        secondList.push_back(std::make_unique<RetailVehicleController>(ai, vehicle, retail_ai::scriptedVehicle, initial));
        break;
    }
}

void RetailAiManager::addAI(RetailAiNpc &npc, std::uint32_t initial)
{
    std::unique_ptr<RetailNpcController> controller;
    const std::int32_t category = npc.category428();
    switch (category) {
    case 0:
        controller = std::make_unique<RetailCivPassiveController>(ai, npc, retail_ai::civPassive, initial == 0 ? 1u : initial);
        break;
    case 1:
    case 2:
        controller = std::make_unique<RetailCivAgressiveController>(ai, npc, initial == 0 ? 1u : initial);
        break;
    case 3: {
        auto cop = std::make_unique<RetailCopController>(ai, npc, initial == 0 ? 1u : initial);
        cop->onEvent(wantedLevelChanged(), ai.events.manager());
        controller = std::move(cop);
        break;
    }
    case 5:
        controller = std::make_unique<RetailGuardController>(ai, npc, initial == 0 ? 3u : initial);
        break;
    case 6:
        controller = std::make_unique<RetailCivPassiveController>(ai, npc, retail_ai::npcScripted, initial == 0 ? 1u : initial);
        break;
    default:
        ai.world.invalidAiType(category); // "AIManager was asked to addAI on an invalid AI Type: %i\n"
        return;
    }
    firstList.push_back(std::move(controller));
}

// OG-678 (deviation, AI.md): EventManager::detach 0x35488d appends to pendingDetaches[200] without a bound test. The
// 201st entry overwrites the count with its event id, and most of the queue is lost. The original deletes controllers
// without a refresh between them; only the small number of living objects keeps it below the limit. Here the queue is
// applied once it is more than half full, before a controller is destroyed: nothing iterates the groups then, and the
// result is that of one refresh after the last deletion. Half of the queue stays free for what the end of the session
// detaches after clean. While an event is dispatched refresh does nothing; a queue without room is an error here then,
// before any destructor runs.
void RetailAiManager::makeRoomForDetaches()
{
    constexpr std::int32_t mostOfOneController = 6; // ~CopVehicleController: 16, 23, 24, 22, then 19, 22
    auto &events = ai.events.manager();
    if (events.pendingDetachCount() > RetailEventManager::capacity / 2)
        events.refresh();
    if (events.pendingDetachCount() + mostOfOneController > RetailEventManager::capacity)
        throw RetailEventError("AIManager deletes a controller while an event is dispatched and pendingDetaches[200] is "
                               "full (EventManager::detach 0x35488d would overwrite its count).");
}

void RetailAiManager::removeNpcTarget(RetailAiObject target)
{
    for (auto it = firstList.begin(); it != firstList.end(); ++it) {
        if ((*it)->controlled().object() == target) {
            makeRoomForDetaches();
            auto owned = std::move(*it);
            owned.reset(); // delete node->receiver (D0), then unlink and free the node
            firstList.erase(it);
            return;
        }
    }
}

void RetailAiManager::removeVehicleTarget(RetailAiObject target)
{
    for (auto it = secondList.begin(); it != secondList.end(); ++it) {
        if ((*it)->controlled().object() == target) {
            makeRoomForDetaches();
            auto owned = std::move(*it);
            owned.reset();
            secondList.erase(it);
            return;
        }
    }
}

void RetailAiManager::removeAI(RetailAiVehicle &vehicle) { removeVehicleTarget(vehicle.object()); }

void RetailAiManager::removeAI(RetailAiNpc &npc) { removeNpcTarget(npc.object()); }

void RetailAiManager::clean()
{
    while (!firstList.empty()) {
        makeRoomForDetaches();
        firstList.front().reset();
        firstList.pop_front();
    }
    while (!secondList.empty()) {
        makeRoomForDetaches();
        secondList.front().reset();
        secondList.pop_front();
    }
    makeRoomForDetaches();
    ai.events.detach(17, *this);
    ai.events.detach(18, *this);
    ai.events.detach(20, *this);
    ai.events.detach(21, *this);
}

void RetailAiManager::onEvent(const RetailEvent &event, RetailEventManager &)
{
    switch (event.eventId()) {
    case 17: // EvNPCDeath
    case 18: // EvNPCDespawn
        removeNpcTarget(aiEvent(event).subject());
        break;
    case 20: // EvVehicleDestroyed
    case 21: // EvVehicleDeactivated
        removeVehicleTarget(aiEvent(event).subject());
        break;
    }
}

// ---------------------------------------------------------------- NPC AI operations
void retailNpcClearOnAlert(RetailAiNpcCore &npc)
{
    npc.setCoreTarget(nullptr);
    if (npc.coreFlags356() & 0x200u)
        npc.raiseNpcEvent(19);
    npc.coreFlags356() &= ~0x12380u;
}

void retailNpcAttackTarget(RetailAiNpcCore &npc, RetailAiObject object)
{
    npc.equipWeapon(false, false);
    if (object) {
        npc.setCoreTarget(object);
    } else {
        npc.acquireTarget();
        npc.setCoreTarget(npc.coreTarget());
    }
    const std::uint32_t flags = npc.coreFlags356();
    if (!(flags & 0x40u)) {
        npc.coreFlags356() = (flags & ~0x800000u) | 0x40u;
        npc.setAttackState452(false);
    }
}

void retailNpcTriggerCombatSFX(RetailAiGlobals &globals, RetailAiCombatSfxHost &host, std::int32_t type)
{
    if (!type)
        return;
    const auto now = static_cast<std::int32_t>(host.realTime());
    if (now < globals.combatSfxTimer + 5000)
        return;
    if (host.sfxRand48() % 100 <= 50) {
        globals.combatSfxTimer = now;
        return;
    }
    std::int32_t soundId;
    switch (type) {
    case 1:
        soundId = host.sfxRand48() % 2 == 1 ? 68 : 72;
        break;
    case 2:
        soundId = host.sfxRand48() % 2 == 1 ? 84 : 56;
        break;
    case 3:
        soundId = 96;
        break;
    case 5:
        soundId = 87;
        break;
    case 4:
        soundId = 58;
        break;
    case 6:
        soundId = host.sfxRand48() % 2 == 1 ? 64 : 55;
        break;
    default:
        return;
    }
    host.playSound(soundId);
    for (RetailAiCombatNpc *npc : host.category5Objects())
        if (npc->combatFlags356() & 0x40u)
            npc->setCombatAttackState452(true);
}

void retailNpcDetect(RetailAiDetectNpc &npc, RetailAiDetectHost &host)
{
    if (host.inCinematic())
        npc.detectFlags356() |= 0x800000u;
    else
        npc.detectFlags356() &= ~0x800000u;
    RetailAiObject target = npc.detectTarget();
    if (!target || !npc.hasSceneNode() || !host.objectHasSceneNode(target))
        return;
    const std::int32_t type = host.objectCategory(target);
    if ((type == 5 || type == 8) && (host.objectMovementFlags(target) & 0x400u) && host.objectVehicle(target))
        npc.storeDetectTarget(host.objectVehicle(npc.detectTarget())); // getVehicle read twice (0x2ff33e / 0x2ff350)
    const RetailAiObject player = host.detectPlayer();
    const RetailAiPoint targetPosition = host.objectPosition(npc.detectTarget());
    const RetailAiPoint position = npc.detectPosition();
    const float dx = targetPosition[0] - position[0], dy = targetPosition[1] - position[1],
                dz = targetPosition[2] - position[2];
    const float distanceSquared = dx * dx + dy * dy + dz * dz;
    RetailAiPoint point{0, 0, 0};
    std::uint32_t flags = npc.detectFlags356();
    auto lost = [&](std::uint32_t current) {
        if (current & 0x200u) {
            npc.detectFlags356() = current & ~0x240u;
            npc.raiseDetectEvent(19);
        }
    };
    auto detected = [&]() {
        npc.raiseDetectEvent(18);
        npc.detectFlags356() = (npc.detectFlags356() | 0x200u) & ~8u;
    };
    auto arrestCheck = [&]() {
        if (player && npc.detectTarget() == player && distanceSquared <= 40000.0f &&
            static_cast<std::int32_t>(host.detectPlayerFlags240()) < 0)
            npc.arrest();
    };
    if (flags & 0x100u) {
        if (distanceSquared <= npc.searchRadiusSquared()) {
            if (npc.detectCanSee(npc.detectTarget(), point)) {
                if (!(npc.detectFlags356() & 0x200u))
                    detected();
                if (npc.detectCategory428() == 3)
                    arrestCheck();
                return;
            }
            flags = npc.detectFlags356();
        }
        lost(flags);
        return;
    }
    if (distanceSquared <= npc.searchRadiusSquared()) {
        if (npc.detectCanSee(npc.detectTarget(), point)) {
            if (npc.detectFlags356() & 0x200u)
                return;
            const RetailAiPoint f = npc.front();
            const float dot = dx * f[0] + dy * f[1] + dz * f[2];
            const double length = std::sqrt(static_cast<double>(distanceSquared));
            const RetailAiPoint g = npc.front();
            const double frontLength = std::sqrt(static_cast<double>(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]));
            const float cosine = dot / (static_cast<float>(length) * static_cast<float>(frontLength));
            // irr::core::clamp(cosine, -1, 1) = min_(max_(v, low), high).
            const float low = cosine < -1.0f ? -1.0f : cosine;
            const float clamped = low < 1.0f ? low : 1.0f;
            if (std::acos(clamped) <= 1.5f || distanceSquared <= 0.0625f * npc.searchRadiusSquared())
                detected();
            arrestCheck();
            return;
        }
        flags = npc.detectFlags356();
    }
    lost(flags);
}

// ---------------------------------------------------------------- RetailNpc binding
RetailAiNpcBinding::RetailAiNpcBinding(RetailNpc &value, RetailAiNpcBindingHost &owners) : npc(value), host(owners) {}

RetailAiObject RetailAiNpcBinding::object() { return &npc; }
std::uint32_t &RetailAiNpcBinding::flags356() { return npc.flags356Word(); }
std::int32_t RetailAiNpcBinding::category428() { return npc.npcCategory428(); }
std::uint32_t RetailAiNpcBinding::flags4() { return npc.flags(); }
std::uint32_t &RetailAiNpcBinding::movementFlags() { return npc.movementState().movementFlags; }
RetailAiObject RetailAiNpcBinding::target()
{
    const auto entity = npc.target().entity();
    if (!entity)
        return nullptr;
    auto *object = dynamic_cast<RetailLevelObject *>(entity.get());
    if (!object)
        throw RetailAiError("NPC target is not a LevelObject.");
    return object;
}
RetailAiPoint RetailAiNpcBinding::searchOrigin() { return npc.searchOriginValue(); }
std::array<float, 4> RetailAiNpcBinding::rotation372() { return npc.rotation372(); }
void RetailAiNpcBinding::goToNextPoint(bool repeat) { npc.goToNextPoint(repeat); }
void RetailAiNpcBinding::wait(std::int32_t duration) { npc.wait(duration); }
void RetailAiNpcBinding::goToLocation(const RetailAiPoint &p) { npc.goToLocation(p); }
void RetailAiNpcBinding::runToLocation(const RetailAiPoint &p) { npc.runToLocation(p); }
void RetailAiNpcBinding::setTarget(RetailAiObject o)
{
    npc.setTarget(o ? std::static_pointer_cast<RetailTargetEntity>(o->shared_from_this()) : nullptr);
}
void RetailAiNpcBinding::attackTarget(RetailAiObject o) { retailNpcAttackTarget(*this, o); }
void RetailAiNpcBinding::goToVehicle(RetailAiObject vehicle, bool a, bool b, bool c, bool d)
{
    npc.goToVehicle(host.npcVehicle(vehicle), a, b, c, d);
}
void RetailAiNpcBinding::clearOnAlert() { retailNpcClearOnAlert(*this); }
void RetailAiNpcBinding::freeze() { retailNpcFreeze(host.combat(npc)); }
void RetailAiNpcBinding::flee(const RetailAiPoint &p) { retailNpcFlee(host.combat(npc), p); }
void RetailAiNpcBinding::goToIdle() { npc.goToIdle(); } // Character::goToIdle0x2f1cfd (OG-111)
bool RetailAiNpcBinding::canSeeLevelObject(RetailAiObject o, RetailAiPoint &p) { return host.canSeeLevelObject(npc, o, p); }
void RetailAiNpcBinding::setRotation(const std::array<float, 4> &q) { npc.setRotation(q); }
std::int32_t RetailAiNpcBinding::weaponType()
{
    RetailWeapon *weapon = npc.getWeapon();
    if (!weapon)
        throw RetailAiError("NPC without a weapon: the original dereferences getWeapon().");
    return weapon->weaponType();
}
RetailAiPoint RetailAiNpcBinding::position() { return npc.getPosition(); }
RetailAiPoint RetailAiNpcBinding::nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &p)
{
    return host.nextRandomPos(npc, a, b, p);
}
bool RetailAiNpcBinding::isEnabled() { return (npc.flags() & 1u) != 0; } // LevelObject::isEnabled0x31683d
void RetailAiNpcBinding::enable() { npc.enable(); }
void RetailAiNpcBinding::disable() { npc.disable(); }
bool RetailAiNpcBinding::sceneVisible() { return host.sceneVisible(npc); }
void RetailAiNpcBinding::show() { host.show(npc); }
void RetailAiNpcBinding::getOutOfVehicle(bool a, bool b) { host.getOutOfVehicle(npc, a, b); }
void RetailAiNpcBinding::setAttackState452(bool v) { npc.setAttackState452(v); }
void RetailAiNpcBinding::equipWeapon(bool a, bool b) { retailNpcEquipWeapon(host.combat(npc), a, b); }
void RetailAiNpcBinding::acquireTarget() { retailNpcAcquireTarget(host.combat(npc)); }
void RetailAiNpcBinding::raiseNpcEvent(std::int32_t state) { host.raiseNpcEvent(state, npc); }

void RetailAiNpcBinding::storeDetectTarget(RetailAiObject o)
{
    // _detect stores Character+260 directly (0x2ff352), not through SetTarget.
    npc.RetailCharacter::setTarget(o ? std::static_pointer_cast<RetailTargetEntity>(o->shared_from_this()) : nullptr);
}
bool RetailAiNpcBinding::hasSceneNode() { return npc.sceneNode() != nullptr; }
float RetailAiNpcBinding::searchRadiusSquared() { return npc.searchRadiusSquaredValue(); }
RetailAiPoint RetailAiNpcBinding::front() { return npc.getFront(); }
void RetailAiNpcBinding::arrest() { retailNpcArrest(host.combat(npc)); }

RetailAiBoundNpcHost::RetailAiBoundNpcHost(std::function<RetailAiManager &()> manager, RetailAiGlobals &globals,
                                           RetailAiCombatSfxHost &sounds, RetailAiDetectHost &detect)
    : aiManager(std::move(manager)), aiGlobals(globals), sfx(sounds), detection(detect)
{
    if (!aiManager)
        throw std::invalid_argument("RetailAiBoundNpcHost needs the AIManager::getInstance 0x2dbae9 owner.");
}

void RetailAiBoundNpcHost::detect(RetailNpc &npc) { retailNpcDetect(aiBinding(npc), detection); }

void RetailAiBoundNpcHost::attackTarget(RetailNpc &npc, const std::shared_ptr<RetailTargetEntity> &target)
{
    RetailAiObject object = nullptr;
    if (target) {
        object = dynamic_cast<RetailLevelObject *>(target.get());
        if (!object)
            throw RetailAiError("attackTarget target is not a LevelObject.");
    }
    retailNpcAttackTarget(aiBinding(npc), object);
}

void RetailAiBoundNpcHost::triggerCombatSFX(std::int32_t type) { retailNpcTriggerCombatSFX(aiGlobals, sfx, type); }

// NPC::clean: AIManager::getInstance 0x2dbae9 ->removeAI(this) 0x3407e5.
void RetailAiBoundNpcHost::removeAI(RetailNpc &npc) { aiManager().removeAI(aiBinding(npc)); }

// ---------------------------------------------------------------- OG-142 vehicle binding
RetailAiVehicleBinding::RetailAiVehicleBinding(RetailVehicle &value, RetailAiVehicleBindingHost &owner)
    : vehicle(value), host(owner)
{
}

RetailAiObject RetailAiVehicleBinding::object() { return &vehicle; }
std::int32_t RetailAiVehicleBinding::kind240() { return vehicle.kind240(); }
std::uint32_t &RetailAiVehicleBinding::flags344() { return vehicle.aiFlags(); }
RetailAiObject RetailAiVehicleBinding::aiTarget() { return vehicle.aiTarget(); }
void RetailAiVehicleBinding::setAiTarget(RetailAiObject target) { vehicle.setAiTarget(target); }
float RetailAiVehicleBinding::unknown188() { return vehicle.unknown188(); }
float RetailAiVehicleBinding::unknown780Value() { return vehicle.unknown780(); }
void RetailAiVehicleBinding::setAiSpeed(float value) { vehicle.setAiSpeed(value); }
RetailAiNpc *RetailAiVehicleBinding::driver() { return host.driverNpc(vehicle); }
void RetailAiVehicleBinding::setDriver(RetailAiNpc *npc) { host.setDriver(vehicle, npc); }
RetailAiPoint RetailAiVehicleBinding::position() { return vehicle.getPosition(); } // vt+0x30 LevelObject::GetPosition
RetailAiPoint RetailAiVehicleBinding::nextRandomPos(std::int32_t a, std::int32_t b, const RetailAiPoint &from)
{
    return host.nextRandomPos(vehicle, a, b, from);
}
const RetailNpcPath *RetailAiVehicleBinding::pathToFollow() { return vehicle.pathToFollow(); }
void RetailAiVehicleBinding::setCurrentWaypoint(std::int32_t value) { vehicle.setCurrentWaypoint(value); }
bool RetailAiVehicleBinding::isLoopingOnPathToFollow() { return vehicle.isLoopingOnPathToFollow(); }
void RetailAiVehicleBinding::wait(std::int32_t seconds) { vehicle.wait(seconds); }
void RetailAiVehicleBinding::freeze() { vehicle.freeze(); }
void RetailAiVehicleBinding::driveToLocation(const RetailAiPoint &point, bool flag) { vehicle.driveToLocation(point, flag); }
void RetailAiVehicleBinding::flee(const RetailAiPoint &point) { vehicle.flee(point); }
void RetailAiVehicleBinding::clearOnAlert() { vehicle.clearOnAlert(); }
void RetailAiVehicleBinding::stopSiren() { vehicle.stopSiren(); }

bool RetailAiBoundNpcHost::attackCurrentTarget(RetailNpc &npc) { return retailNpcAttackCurrentTarget(combat(npc)); }
bool RetailAiBoundNpcHost::isTargetInRange(RetailNpc &npc, float range, float cone) {
    return retailCharacterIsTargetInRange(combat(npc).characterContext(), range, cone);
}
void RetailAiBoundNpcHost::switchAnimation(RetailNpc &npc) { retailCharacterSwitchAnimation(combat(npc).characterContext()); }
void RetailAiBoundNpcHost::goToCombatIdle(RetailNpc &npc) { retailCharacterGoToCombatIdle(combat(npc).characterContext()); }
void RetailAiBoundNpcHost::die(RetailNpc &npc, bool animate) { retailNpcDie(combat(npc), animate); }
