#include "retail_mission.h"
#include "retail_factions.h"
#include "retail_hud.h"
#include "retail_libgcc.h"
#include "retail_mission_lifecycle.h"
#include "retail_player.h"
#include "retail_save.h"
#include "retail_script_vm.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <stdexcept>
#include <utility>

bool RetailScriptObjectMotion::stopped() const
{
    // Script::executeCommand opcode 5 waits for these predicates; it never calls Stop().
    if (player || category == 1) return (flags & 0xfe) == 0;
    if (category == 2 || category == 3) return speed == 0.f;
    if (category == 5) return (flags & 0x4000) != 0;
    return true;
}

bool retailEscapeReached(const RetailEscapePositions& positions, float distanceCm)
{
    const float x = positions.player[0] - positions.target[0];
    const float y = positions.player[1] - positions.target[1];
    const float z = positions.player[2] - positions.target[2];
    return std::sqrt(x * x + y * y + z * z) >= distanceCm;
}

void RetailWantedState::setLevel(int32_t value)
{
    manager_.scriptSetWantedLevel(value, host());
}

void RetailWantedState::setPursuers(unsigned count)
{
    // EvNPC (16) from a category-3 NPC: state 18 arrived, 19 removed (WantedLevelManager::onEvent). OG-524: +72 also
    // counts the 18 / 19 the AIManager cops raise themselves, so only this count's change since the last call is
    // delivered (with no such cop, +72 is the count, as before).
    const int64_t target = int64_t(manager_.copCount) - int64_t(standInPursuers_) + int64_t(count);
    while (int64_t(manager_.copCount) < target) manager_.onEvent({retailWantedEvNpc, 18, 3}, host());
    while (int64_t(manager_.copCount) > target) manager_.onEvent({retailWantedEvNpc, 19, 3}, host());
    standInPursuers_ = count;
}

bool RetailWantedState::update(double deltaMs)
{
    const auto before = manager_.level;
    manager_.update(deltaMs, host());
    return manager_.level < before;
}

namespace {
using Object = RetailScriptObject;
constexpr int32_t categoryVehicle = 3, categoryNpc = 5;
constexpr int32_t dialogSlot = 2;

[[noreturn]] void unbound(const char* callee)
{
    throw RetailScriptError(std::string("unbound host: ") + callee);
}

template <class Fn> const Fn& need(const Fn& hook, const char* callee)
{
    if (!hook) unbound(callee);
    return hook;
}

RetailCinematicPhase cinematicPhaseOf(int32_t state)
{
    // ScriptManager::State0..State6 are, in order, the RetailCinematicPhase values.
    if (state < 0 || state > 6) throw RetailScriptError("Invalid ScriptManager state " + std::to_string(state) + ".");
    return static_cast<RetailCinematicPhase>(state);
}

const RetailMissionHooks noMissionHooks{};
const RetailTravelHooks noTravelHooks{};
}

// RetailScriptHost over the native hooks of one RetailScriptExecution call. Each method
// either reaches the native backend of the original callee, or throws "unbound host".
// "Fused" commands (6, 7, 21, 25, 26, 29, 34, 35, 46) map one native hook onto the whole
// command; their remaining world calls only feed values back into the same command, so the
// adapter answers them neutrally and the hook runs once (SCRIPT_VM.md, Production binding).
class RetailMissionScriptHost final : public RetailScriptHost {
public:
    RetailMissionScriptHost(RetailScriptExecution& owner, const RetailScriptExecution::Call& call)
        : e(owner), c(call) {}

    // ---- object lookup ----
    Object player() override { return handle("Player"); }
    Object gameObjectByName(const std::string& name, bool) override
    {
        // Objects are resolved by name in the native hooks, which reject unknown names.
        return name.empty() ? 0 : handle(name);
    }
    std::vector<Object> gameObjects() override
    {
        if (opcode() != 46) unbound("GameObjectManager::GetFirst 0x00314ff5");
        // Opcode 46 visits every faction 1/2 NPC with setNextAnimation(-1) and attackTarget(0):
        // the native factionsAttack hook (OG-423).
        need(m().factionsAttack, "GameObjectManager::GetFirst 0x00314ff5 (opcode 46 factionsAttack)")();
        return {};
    }
    int32_t objectCategory(Object object) override
    {
        if (opcode() == 21) return 0; // fused Enable
        // LevelObject::s_type[getObjectType()]: PlayerTest sets objectType 254 and s_type[254] = 8
        // (PlayerTest ctor, PlayerTest.cpp:2199); level objects take s_type from their record type.
        if (object == player()) return 8;
        if (const auto* found = record(object); found && found->metatype >= 0 && found->metatype < 256 &&
                                                t().objects->category[found->metatype] != -1)
            return t().objects->category[found->metatype];
        return motion(object, "LevelObject::s_type (objectCategory)").category;
    }
    std::optional<std::string> objectName(Object object) override { return name(object); }

    // ---- LevelObject ----
    bool isEnabled(Object object) override
    {
        if (opcode() == 21) return false; // fused Enable: placeActor re-enables natively
        // OG-174: WaitCheckpointCar (105) disables its checkpoint while the player is out of the
        // required car, then tests isEnabled before enabling it again.
        if (t().checkpointEnabled)
            if (const auto enabled = t().checkpointEnabled(name(object))) return *enabled;
        if (contains(e.activeCheckpoints, name(object))) return true;
        // The vehicle the native player occupies is enabled.
        if (t().occupiedVehicle && object == occupiedVehicle()) return true;
        // OG-293: an object the native playback holds (RetailTravelHooks::playbackObject).
        if (const auto held = playbackObject(object)) return held->enabled;
        unbound("LevelObject::isEnabled 0x0031683d");
    }
    void enable(Object object) override
    {
        const auto op = opcode();
        if (op == 21) {
            if (fuse()) need(m().placeActor, "LevelObject::enable 0x00316f55 (opcode 21 placeActor)")(
                decodeCityScriptActorPlacement(raw()));
            return;
        }
        if ((op == 64 || op == 105) && t().setActive) {
            t().setActive(name(object), true);
            if (!contains(e.activeCheckpoints, name(object))) e.activeCheckpoints.push_back(name(object));
            return;
        }
        unbound("LevelObject::enable 0x00316f55");
    }
    void disable(Object object) override
    {
        const auto& target = name(object);
        if (contains(e.activeCheckpoints, target)) {
            need(t().setActive, "LevelObject::disable 0x00316e81 (checkpoint setActive)")(target, false);
            erase(e.activeCheckpoints, target);
            return;
        }
        if (opcode() == 22 && m().placeActor) {
            m().placeActor(decodeCityScriptActorPlacement(raw()));
            return;
        }
        if (m().disableActor) {
            m().disableActor(target, true);
            return;
        }
        if (m().placeActor) {
            m().placeActor({CityScriptActorAction::disable, target, {}});
            return;
        }
        unbound("LevelObject::disable 0x00316e81");
    }
    bool isDead(Object object) override
    {
        if (m().actorKilled) return m().actorKilled(name(object));
        // OG-293: vt+0x54 of a playback object (Character::isDead 0x2f1f1d, Vehicle::isDead 0x307b71).
        if (const auto held = playbackObject(object); held && held->dead) return *held->dead;
        unbound("LevelObject::isDead 0x002f74f5");
    }
    void showHighlight(Object object, int32_t id) override
    {
        const auto& target = name(object);
        switch (opcode()) {
        case 89: case 105: track(target, id != -1); return; // the vehicle "get in" highlight
        case 101: // OG-293: WaitEscape's highlight 0 (hidden target, its vehicle) and -1 (release, non-NPC)
            playbackHighlight(object, id);
            return;
        case 108: need(m().markLockTarget, "LevelObject::showHighlight 0x00316d09 (markLockTarget)")(target, id != -1); return;
        case 87:
            if (id == -1) {
                need(m().clearKilledTarget, "LevelObject::showHighlight 0x00316d09 (clearKilledTarget)")(target);
                return;
            }
            // WaitKilled shows the same highlight 0 + minimap marker as WaitForLock (108).
            need(m().markLockTarget, "LevelObject::showHighlight 0x00316d09 (markLockTarget)")(target, true);
            return;
        default:
            if (id == -1 && contains(e.trackedVehicles, target)) {
                track(target, false);
                return;
            }
        }
        unbound("LevelObject::showHighlight 0x00316d09");
    }
    bool isPhotographed(Object) override { unbound("LevelObject::isPhotographed 0x002f1441"); }
    int32_t metatype(Object object) override
    {
        if (const auto* found = record(object); found && found->metatype >= 0) return found->metatype;
        unbound("LevelObject::GetMetatype 0x00316a51");
    }
    void stop(Object object) override
    {
        // StopObject (99, 0x33a280) and the WaitCheckpoint stop call the LevelObject::Stop virtual
        // (vtable +0x70); for the player that is PlayerTest::Stop 0x301a3d. OG-174: no vehicle exit
        // happens here; the script's exit is ActorGetOut (39, 0x33af0c: PlayerTest::stopDriving).
        if (t().stopObject) {
            t().stopObject(name(object));
            return;
        }
        unbound("LevelObject::Stop 0x00316839");
    }
    // LevelObject::GetSpeed is virtual (vt+0x58). OG-175 review: on a Vehicle it is Vehicle::GetSpeed 0x00307ba5 (the
    // _ZTV7Vehicle slot), which opcode 86 DriveBad reads at 0x0033c346 and MissionConditionDriveWell::evaluate at
    // 0x00336e4c; a name with a genuine Vehicle (RetailTravelHooks::driveWellVehicle) answers RetailVehicle::GetSpeed.
    float speed(Object object) override
    {
        if (t().driveWellVehicle)
            if (auto* vehicle = t().driveWellVehicle(name(object))) return vehicle->speedKmh();
        return motion(object, "LevelObject::GetSpeed 0x002f1431").speed;
    }
    RetailScriptVec3 position(Object object) override
    {
        if (fusedOpcode()) return nan3();
        // Objects the native playback moves report their live position.
        if (t().objectPosition)
            if (const auto live = t().objectPosition(name(object))) return {(*live)[0], (*live)[1], (*live)[2]};
        // Static level objects (checkpoints, shops, markers, cameras, paths) keep the position
        // LevelObject::Load gave them.
        if (const auto* found = record(object)) {
            switch (found->tag) {
            case 6: case 7: case 10: case 13: case 14:
                return {found->position[0], found->position[1], found->position[2]};
            default: break;
            }
        }
        unbound("LevelObject::GetPosition 0x0031684d");
    }
    RetailScriptQuaternion rotation(Object) override
    {
        if (opcode() == 21) return {};
        unbound("LevelObject::GetRotation 0x00316899");
    }
    void setPosition(Object, const RetailScriptVec3&) override
    {
        if (opcode() == 21) return;
        unbound("LevelObject::SetPosition 0x00316861");
    }
    void setRotation(Object, const RetailScriptQuaternion&) override
    {
        if (opcode() == 21) return;
        unbound("LevelObject::SetRotation 0x00316881");
    }
    RetailScriptVec3 front(Object object) override
    {
        if (fusedOpcode()) return nan3();
        // OG-646: MoveTo's target (0x33bb0a..0x33bb14, vt+0x3c).
        if (t().objectFront)
            if (const auto live = t().objectFront(name(object))) return {(*live)[0], (*live)[1], (*live)[2]};
        unbound("LevelObject::GetFront 0x0031782d");
    }
    uint16_t materialId(Object) override
    {
        if (opcode() == 21) return 0;
        unbound("LevelObject::GetMatID 0x00316831");
    }
    uint16_t triangleId(Object) override
    {
        if (opcode() == 21) return 0;
        unbound("LevelObject::GetTriID 0x00317825");
    }
    void initPhysics(Object, uint16_t, uint16_t, const RetailScriptVec3&) override
    {
        if (opcode() == 21) return;
        unbound("PhysicAttributes::Init 0x003200f9");
    }
    bool sceneNodeVisible(Object object) override
    {
        // OG-293: WaitEscape 0x33a0cc: LevelObject +0x14 (the highlight node) non-NULL and its vt+0x48.
        if (const auto held = playbackObject(object)) return held->highlightVisible;
        unbound("ISceneNode::isVisible (LevelObject +20)");
    }
    uint32_t objectFlags(Object) override
    {
        const auto op = opcode();
        if (op == 21 || op == 23) return 0; // fused read-modify-write of bit 0x400
        unbound("LevelObject +4 flags");
    }
    void setObjectFlags(Object object, uint32_t flags) override
    {
        if (opcode() == 23 && flags == 0x400u) {
            // Release: the pending-disable bit, the native disableActor(name, false).
            need(m().disableActor, "LevelObject +4 flags store (opcode 23 disableActor)")(name(object), false);
            return;
        }
        unbound("LevelObject +4 flags store");
    }
    void setAnimation(Object, const std::string&, int32_t, bool, bool, bool) override
    {
        const auto op = opcode();
        if (op == 6 || op == 7) {
            if (fuse()) need(m().animateActor, "LevelObject::setAnimation 0x002f7505 (animateActor)")(
                decodeCityScriptActorAnimation(raw()));
            return;
        }
        unbound("LevelObject::setAnimation 0x002f7505");
    }
    void setNextAnimation(Object, const std::string&, int32_t, bool, bool, bool) override
    {
        if (opcode() == 7 && fusedCommandDone()) return;
        unbound("LevelObject::setNextAnimation(const char*) 0x002f7509");
    }
    void setNextAnimationIndex(Object, int32_t, int32_t, bool, bool, bool) override
    {
        if (fusedOpcode()) return;
        unbound("LevelObject::setNextAnimation(int) 0x002f750d");
    }
    void setAnimationSpeedMultiplier(Object, int32_t) override { unbound("LevelObject::setAnimationSpeedMultiplier 0x002f7501"); }

    // ---- Character ----
    Object vehicle(Object character) override
    {
        if (character == player()) {
            // OG-635: the Player's slot is the thunk 0x30121c to PlayerTest::getVehicle 0x301231, which is NULL in a
            // cinematic while +0x178 is clear and blocking commands are not skipped. occupiedVehicle is the plain word
            // (+0xc0 under +0xf0 0x400), as playerFlags and isEnabled still read it.
            if (t().playerCar && t().playerCarHost && !t().playerCar->getVehicle(*t().playerCarHost)) return 0;
            return occupiedVehicle();
        }
        // OG-293: a playback Character's vehicle (Character::initInVehicle stores it with bit 0x400).
        if (const auto held = playbackObject(character); held && held->inVehicle)
            return held->vehicle.empty() ? 0 : handle(held->vehicle);
        unbound("Character::getVehicle 0x002f1459");
    }
    uint32_t movementFlags(Object character) override
    {
        // OG-293: WaitEscape reads only bit 0x400 of an NPC's Character +0xec (0x33b73c `ldr r3, [r4, r3]`,
        // `lsls r0, r3, #0x15`), so the playback's in-vehicle state is the whole value it reads.
        if (opcode() == 101 && !m().objectMotion)
            if (const auto held = playbackObject(character); held && held->inVehicle)
                return *held->inVehicle ? 0x400u : 0u;
        // OG-646: MoveTo (24) reads only bit 0x400 of the Player's Character +0xec, which is PlayerTest +0xf0: the
        // native occupancy, as playerFlags reads it.
        if (opcode() == 24 && character == player() && !m().objectMotion && t().occupiedVehicle)
            return t().occupiedVehicle().empty() ? 0u : 0x400u;
        return motion(character, "Character +236").flags;
    }
    void walkToLocation(Object, const RetailScriptVec3&) override { moveActor(25, "Character::walkToLocation 0x002f400d"); }
    void runToLocation(Object, const RetailScriptVec3&) override { moveActor(26, "Character::runToLocation 0x002f3fa5"); }
    void setTurnDirection(Object character, const RetailScriptVec3& direction) override
    {
        if (fusedOpcode()) return;
        if (character == player() && t().playerSetTurnDirection) { // OG-646
            t().playerSetTurnDirection({direction.x, direction.y, direction.z});
            return;
        }
        unbound("Character::setTurnDirection 0x002f2119");
    }
    void startTurn(Object character, float speed) override
    {
        if (character == player() && t().playerStartTurn) { // OG-646
            t().playerStartTurn(speed);
            return;
        }
        unbound("Character::startTurn 0x002f1781");
    }
    void initInVehicle(Object, Object) override { unbound("Character::initInVehicle 0x002f48b1"); }
    void goToVehicle(Object, Object, bool, bool, bool, bool) override { unbound("Character::goToVehicle 0x002f2ed9"); }
    void getOutOfVehicle(Object, bool, bool) override { unbound("Character::getOutOfVehicle 0x002f4ead"); }
    void setFollowTarget(Object, Object) override { unbound("Character +264 follow target"); }
    void setHealth(Object, int32_t) override { unbound("Character +220 health"); }
    void setTarget(Object, Object) override
    {
        if (opcode() == 29) return;
        unbound("Character::SetTarget 0x002f147d");
    }

    // ---- NPC ----
    uint32_t npcFlags(Object npc) override
    {
        if (fusedOpcode()) return 0;
        return motion(npc, "NPC +356 flags").flags;
    }
    void setNpcFlags(Object, uint32_t) override
    {
        if (fusedOpcode()) return;
        unbound("NPC +356 flags store");
    }
    int32_t npcFaction(Object npc) override
    {
        // OG-181: the NPC's own +424 word, inside fused commands too (ActorAttack 29 passes it to
        // Factions::setFactionAsEnemy, opcode 46 tests it for 1 / 2).
        return need(t().npcFaction, "NPC +424 faction")(name(npc));
    }
    void setNpcFaction(Object npc, int32_t faction) override
    {
        const auto op = opcode();
        if ((op == 44 || op == 45) && (faction == 1 || faction == 2)) {
            need(m().setFightSide, "NPC +424 faction store (setFightSide)")(name(npc), faction == 1);
            return;
        }
        unbound("NPC +424 faction store");
    }
    uint32_t npcCategory(Object) override
    {
        if (opcode() == 21) return 0xffffffffu;
        unbound("NPC +428 category");
    }
    void setNpcSearchOrigin(Object, const RetailScriptVec3&) override
    {
        if (opcode() == 21) return;
        unbound("NPC +360 search origin");
    }
    void setNpcChaseVehicle(Object, Object) override { unbound("NPC +320 chase vehicle"); }
    void npcSetWeapon(Object, int32_t) override { unbound("NPC::SetWeapon 0x002fda11"); }
    void npcEquipWeapon(Object, bool, bool) override { unbound("NPC::equipWeapon 0x002fe269"); }
    void npcSetPath(Object, Object) override
    {
        const auto op = opcode();
        if (op == 34 || op == 35) {
            if (fuse()) need(m().actorMove, "NPC::setPathToFollow 0x002fd539 (actorMove)")(
                decodeCityScriptActorMovement(raw()));
            return;
        }
        unbound("NPC::setPathToFollow 0x002fd539");
    }
    Object npcPath(Object) override { unbound("NPC::getPathToFollow 0x002fd4f9"); }
    int32_t npcWaypoint(Object) override { unbound("NPC::getCurrentWaypoint 0x002fd509"); }
    void npcLoopPath(Object, bool) override { unbound("NPC::loopPathToFollow 0x002fd511"); }
    void npcTagForKill(Object npc, bool tag) override { tagForKill(npc, tag, "NPC::tagForKill 0x002fd661"); }
    void npcAttackTarget(Object, Object) override
    {
        if (opcode() == 29) {
            attack();
            return;
        }
        unbound("NPC::attackTarget 0x002fe339");
    }

    // ---- Vehicle ----
    uint32_t vehicleFlags(Object) override { unbound("Vehicle +344 flags"); }
    void setVehicleFlags(Object, uint32_t) override { unbound("Vehicle +344 flags store"); }
    void setVehicleAiTarget(Object, Object) override { unbound("Vehicle +140 AI target"); }
    float vehicleCruiseSpeed(Object) override { unbound("Vehicle +188 cruise speed"); }
    void setVehicleTargetSpeed(Object, float) override { unbound("Vehicle +776 target speed"); }
    int32_t vehicleAiState(Object) override { unbound("Vehicle +240 AI state"); }
    bool vehicleExploding(Object vehicle) override
    {
        return need(t().vehicleExploding, "Vehicle +421 exploding")(name(vehicle));
    }
    bool vehicleExplosionFinished(Object vehicle) override
    {
        // Vehicle +901: RetailVehicle's explosionFinished (postExplosion 0x30a2ad). A vehicle that
        // is not a RetailVehicle instance has no such field natively.
        const auto& target = name(vehicle);
        if (t().vehicleExplosionFinished)
            if (const auto finished = t().vehicleExplosionFinished(target)) return *finished;
        unbound(("Vehicle +901 explosion finished (" + target + " is not a RetailVehicle)").c_str());
    }
    // OG-175: Vehicle +511 of the genuine Vehicle (RetailVehicle::stopFlags / setStopFlags through the
    // RetailTravelHooks::driveWellVehicle adapter). Opcode 86 DriveBad 0x0033a3a8 reads it (ldrb 0x0033c31c) and,
    // when bit 2 (a type-5/8 contact, Vehicle::collision 0x00313820) is set, stores it without that bit
    // (bics/strb 0x0033c322..0x0033c324).
    uint8_t vehicleEventFlags(Object vehicle) override { return retailVehicle(vehicle, "Vehicle +511").flags511(); }
    void setVehicleEventFlags(Object vehicle, uint8_t flags) override
    {
        retailVehicle(vehicle, "Vehicle +511 store").setFlags511(flags);
    }
    // OG-175: opcode 86's other Vehicle reads, the same fields MissionConditionDriveWell::evaluate reads.
    std::array<bool, 4> vehicleWheelContacts(Object vehicle) override
    {
        return retailVehicle(vehicle, "Vehicle +506 wheel contacts").wheelContacts();
    }
    float vehicleSkid(Object vehicle) override { return retailVehicle(vehicle, "Vehicle +648 skid").skid(); }
    Object vehiclePath(Object) override { unbound("Vehicle::getPathToFollow 0x00307f29"); }
    int32_t vehicleWaypoint(Object) override { unbound("Vehicle::getCurrentWaypoint 0x00307f39"); }
    void vehicleSetPath(Object, Object) override { unbound("Vehicle::setPathToFollow 0x00307f69"); }
    void vehicleLoopPath(Object, bool) override { unbound("Vehicle::loopPathToFollow 0x00307f41"); }
    void vehicleTagForKill(Object vehicle, bool tag) override { tagForKill(vehicle, tag, "Vehicle::tagForKill 0x0030a8f5"); }
    void vehicleSetSpeed(Object) override { unbound("Vehicle::setSpeed 0x0030bccd"); }
    void vehicleDriveTo(Object, const RetailScriptVec3&, bool) override { unbound("Vehicle::driveTo 0x003093f1"); }
    void vehicleExplode(Object vehicle) override
    {
        need(m().explodeVehicle, "Vehicle::explode 0x003130a1")(name(vehicle));
    }
    void vehicleStartDriving(Object) override { unbound("Vehicle::startDriving 0x00311149"); }
    // OG-175: Vehicle::getHealth (vt+0x50) 0x00307b69, the health field load (int, converted by the VM).
    float vehicleHealth(Object vehicle) override
    {
        return static_cast<float>(retailVehicle(vehicle, "Vehicle::getHealth 0x00307b69").health());
    }

    // ---- Path / Checkpoint / Shop / Lock ----
    int32_t pathSize(Object) override { unbound("Path::getSize 0x00300b11"); }
    int32_t checkpointRadius(Object object) override { return checkpoint(object, "Checkpoint::getRadius").radius; }
    int32_t checkpointMinimumWanted(Object object) override
    {
        return checkpoint(object, "Checkpoint +88 minimum wanted").minimumWanted;
    }
    int32_t checkpointMaximumWanted(Object object) override
    {
        return checkpoint(object, "Checkpoint +92 maximum wanted").maximumWanted;
    }
    bool checkpointStopsPlayer(Object object) override
    {
        return checkpoint(object, "Checkpoint +96 stops player").stopsPlayer;
    }
    void shopLock(Object shop) override { need(m().setShopUnlocked, "Shop::lock 0x00306341")(name(shop), false); }
    void shopUnlock(Object shop) override { need(m().setShopUnlocked, "Shop::unlock 0x003060dd")(name(shop), true); }
    void shopTrigger(Object shop, bool value) override
    {
        need(t().shopTrigger, "Shop::trigger 0x00305e29")(name(shop), value);
    }
    bool shopTriggered(Object shop) override { return need(t().shopTriggered, "Shop::triggered 0x00305ccd")(name(shop)); }
    Object lockTarget() override
    {
        // Opcode 108 only compares Lock::getInstance()->target with its source object.
        if (opcode() == 108 && e.executing) {
            const Object source = e.machine->source(*e.executing);
            if (source && need(m().actorLocked, "Lock::getInstance 0x002fd1cd (actorLocked)")(name(source)))
                return source;
            return 0;
        }
        unbound("Lock::getInstance 0x002fd1cd");
    }

    // ---- PlayerTest ----
    uint32_t playerFlags() override
    {
        uint32_t flags;
        const auto op = opcode();
        if (m().objectMotion) {
            flags = motion(player(), "PlayerTest flags240").flags;
        } else if ((op == 16 || op == 18) && m().playerScriptedMovement) {
            // The cinematic end commands only clear bit 0x8000 of the value read here.
            flags = m().playerScriptedMovement() ? 0x8000u : 0u;
        } else if (op != 5 && t().occupiedVehicle) {
            // Outside WaitForStop the VM tests only bit 0x400 (in a vehicle) and clears 0x1000
            // (move-to-target, set only by PlayerTest's scripted moveTo, which no native path
            // issues), so the native occupancy is the whole state it reads.
            flags = t().occupiedVehicle().empty() ? 0u : 0x400u;
        } else {
            unbound("PlayerTest flags240");
        }
        lastPlayerFlags = flags;
        return flags;
    }
    void setPlayerFlags(uint32_t flags) override
    {
        // Accepted only when the store leaves the native player state unchanged.
        if (lastPlayerFlags && *lastPlayerFlags == flags) return;
        unbound("PlayerTest flags240 store");
    }
    int32_t playerContext() override { return c.playerContext; }
    void playerAddPhotoTarget(Object) override { unbound("PlayerTest::addPhotoTarget 0x00300f49"); }
    void playerAttack(bool) override
    {
        if (opcode() == 29) {
            attack();
            return;
        }
        unbound("PlayerTest::attack 0x00305a1d");
    }
    void setPlayerPendingVehicle(Object vehicle) override
    {
        playerState("PlayerTest +312").nearVehicle = vehicle ? playerObjectWord(name(vehicle)) : RetailPlayerObjectWord{};
    }
    void setPlayerCheckpointObject(Object object) override
    {
        playerState("PlayerTest +368").moveToTarget = object ? playerObjectWord(name(object)) : RetailPlayerObjectWord{};
    }
    int32_t playerCarState() override
    {
        // PlayerTest +372 of the native PlayerTest state machine (retail_player.h).
        if (t().playerCar) return t().playerCar->carState;
        const auto state = need(t().playerCarState, "PlayerTest +372 car state")();
        if (!state) unbound("PlayerTest +372 car state (door transition)");
        return *state;
    }
    void setPlayerCarState(int32_t state) override
    {
        // The WaitCheckpoint tail's store (Script.cpp:1503).
        if (t().playerCar) {
            t().playerCar->carState = state;
            return;
        }
        // Without a native PlayerTest: accepted only when the car state already has that value.
        if (playerCarState() != state) unbound("PlayerTest +372 car state store");
    }
    // ActorGetIn 0x0033af38: PlayerTest::initDriving 0x00301911 (RetailPlayer::initDriving, the body
    // RetailPlayerObject::initDriving runs over the Player's car host). initDriving itself never calls
    // PlayerTest::moveTo 0x00302361: it stores +368 (and +377) and returns; the walk to the door is a
    // later PlayerTest::Update consumer of +368.
    void playerInitDriving(bool value) override
    {
        if (!t().playerCar || !t().playerCarHost) unbound("PlayerTest::initDriving 0x00301911");
        t().playerCar->initDriving(*t().playerCarHost, value);
    }
    void playerStopDriving(int32_t state, bool left) override
    {
        if (!t().playerCar || !t().playerCarHost) unbound("PlayerTest::stopDriving 0x00304701");
        t().playerCar->stopDriving(*t().playerCarHost, state, left);
    }
    void playerFinishedStopDriving() override
    {
        if (!t().playerCar || !t().playerCarHost) unbound("PlayerTest::finishedStopDriving 0x00301df9");
        t().playerCar->finishedStopDriving(*t().playerCarHost);
    }
    void playerSwitchContext(int32_t, bool) override { unbound("PlayerTest::switchContext 0x00301a75"); }
    int32_t playerAmbientSound() override { unbound("PlayerTest::getAmbientSound 0x00300e0d"); }

    // ---- AI ----
    void aiAddNpc(Object, int32_t) override
    {
        if (fusedOpcode()) return;
        unbound("AIManager::addAI(NPC*) 0x00340455");
    }
    void aiAddVehicle(Object, int32_t) override
    {
        if (opcode() == 21) return;
        unbound("AIManager::addAI(Vehicle*) 0x00340305");
    }
    void aiRemoveNpc(Object) override
    {
        if (fusedOpcode()) return;
        unbound("AIManager::removeAI(NPC*) 0x003407e5");
    }
    void aiRemoveVehicle(Object) override { unbound("AIManager::removeAI(Vehicle*) 0x00340671"); }

    // ---- Camera ----
    void setSceneCamera(Object camera) override
    {
        e.pendingSceneCamera = camera ? std::optional<std::string>(name(camera)) : std::nullopt;
    }
    void cameraEnterMode(int32_t mode, Object, float seconds, int32_t) override
    {
        const auto& select = need(m().selectCamera, "CameraManager::enterMode 0x003322bd (selectCamera)");
        CityScriptCamera camera{std::nullopt, static_cast<int32_t>(std::lround(seconds * 1000.0f))};
        if (mode == 3) {
            if (!e.pendingSceneCamera) unbound("CameraManager::enterMode 0x003322bd (scene mode without a camera)");
            camera.scene = e.pendingSceneCamera;
            if (opcode() == 12) {
                // The original passes ms / 1000.0f; the native hook keeps the authored milliseconds.
                const auto authored = decodeCityScriptCamera(raw());
                camera.transitionMs = e.machine->areBlockingCommandsSkipped() ? 0 : authored.transitionMs;
            }
        } else if (mode != 0 && mode != 2) {
            unbound("CameraManager::enterMode 0x003322bd");
        }
        select(camera);
    }
    void setTouchScreenInputs(bool enabled) override { e.fields.touchScreenInputs = enabled; }

    // ---- Menu / HUD / text ----
    void setTextId(int32_t slot, int32_t text, int32_t* layout) override
    {
        // OG-491: a run that presents the Dialog line itself (MenuManager::setText 0x2e564d, every id).
        if (opcode() == 56 && m().menuText) {
            m().menuText(slot, text, layout);
            return;
        }
        if (slot == dialogSlot && text == -1 && !layout) {
            need(m().clearDialogue, "MenuManager::setText 0x002e564d (clearDialogue)")();
            return;
        }
        unbound("MenuManager::setText(eText, int, int*) 0x002e564d");
    }
    void setTextString(int32_t, const std::string&) override { unbound("MenuManager::setText(eText, const char*, int*) 0x002e51fd"); }
    int32_t textId(int32_t slot) override
    {
        if (opcode() == 56 && m().menuTextId) return m().menuTextId(slot); // OG-491
        unbound("MenuManager::getTextId 0x002e3f31");
    }
    void showDialogArrow() override
    {
        if (opcode() == 56 && m().dialogArrow) return m().dialogArrow(true); // OG-491
        unbound("MenuManager::showDialogArrow 0x002e41cd");
    }
    void hideDialogArrow() override
    {
        if (opcode() == 56 && m().dialogArrow) return m().dialogArrow(false); // OG-491
        if (opcode() == 56) return; // part of the clearDialogue reached through setText(-1)
        unbound("MenuManager::hideDialogArrow 0x002e41a9");
    }
    int32_t dialogBottomLimit() override
    {
        if (opcode() == 56 && m().dialogBottomLimit) return m().dialogBottomLimit(); // OG-491
        unbound("MenuManager +416 dialog bottom limit");
    }
    void setTutorialIds(int32_t title, int32_t text) override
    {
        e.pendingTutorialTitle = title;
        e.pendingTutorialText = text;
    }
    void menuPopTo(const std::string&, bool, bool) override
    {
        if (need(m().menuDepth, "MenuManager::popTo 0x002e6419 (menuDepth)")() > 0)
            need(m().hideTutorial, "MenuManager::popTo 0x002e6419 (hideTutorial)")();
    }
    void menuPopAll(bool) override
    {
        if (need(m().menuDepth, "MenuManager::popAll 0x002e6461 (menuDepth)")() > 0)
            need(m().hideTutorial, "MenuManager::popAll 0x002e6461 (hideTutorial)")();
    }
    void menuPush(const std::string&, bool) override
    {
        if (opcode() != 47) unbound("MenuManager::push 0x002e64bd");
        const auto tutorial = decodeCityScriptTutorial(raw());
        if (!e.pendingTutorialTitle || static_cast<uint32_t>(*e.pendingTutorialTitle) != tutorial.title ||
            static_cast<uint32_t>(*e.pendingTutorialText) != tutorial.text)
            throw RetailScriptError("ShowTutorial pushed without its MenuManager::setTutorialIds pair.");
        need(m().showTutorial, "MenuManager::push 0x002e64bd (showTutorial)")(tutorial);
    }
    int32_t menuDepth() override { return need(m().menuDepth, "MenuManager::getDepth 0x002e465d")(); }
    int32_t menuStateDepth(const std::string&) override
    {
        // Tutorial is the only in-game state a running script can find on the stack.
        return need(m().menuDepth, "MenuState::GetDepth 0x002e7351 (menuDepth)")();
    }
    void pushBlockingTutorial() override
    {
        // GSBlockingTutorial pauses the ScriptManager until it is dismissed; the native
        // blockingTutorial hook shows it and reports the dismissal.
        if (opcode() != 112) unbound("StateMachine::pushState<GSBlockingTutorial> 0x003391f1");
        const auto tutorial = decodeCityScriptTutorial(raw());
        const auto& show = need(m().blockingTutorial, "StateMachine::pushState<GSBlockingTutorial> 0x003391f1");
        if (!show(tutorial)) e.blockingTutorial = tutorial;
    }
    void screenDimensions(int32_t& width, int32_t& height) override
    {
        if (opcode() == 56 && m().screenDimensions) { // OG-491
            const auto size = m().screenDimensions();
            width = size[0];
            height = size[1];
            return;
        }
        unbound("Application::GetScreenDimensions 0x002d483d");
    }
    void hudLimitToWeapon(int32_t weapon) override
    {
        need(m().limitHudWeapon, "CHudManager::limitToWeapon 0x00323cdd")(weapon);
    }
    void hudSwitchWeapon(int32_t) override { unbound("CHudManager::switchWeapon 0x00323d19"); }
    // OG-242: the DriveBad action's CHudManager calls reach the one spy gauge bound to the condition list.
    void hudShowSpyGauge(bool show) override
    {
        spyGauge("CHudManager::showSpyGauge 0x00323841").showSpyGauge(show);
    }
    void hudSetSpyGauge(float fraction) override
    {
        spyGauge("CHudManager +152 Gauge::setPercentage 0x00327f91").setSpyGaugePercentage(fraction);
    }
    void hudBlink(int32_t element) override { need(m().blinkHud, "CHudManager::blink 0x00323705")(element); }
    void hudShow() override { unbound("CHudManager::show 0x003235b1"); }
    void setIntroAnimation(int32_t animation) override
    {
        need(m().selectCinematicAnimation, "AnimObject::SetAnim 0x003493d9 (introAnimation)")(animation);
    }
    void setDialogCharacterAnimation(int32_t animation) override
    {
        if (opcode() == 56 && m().dialogCharacterAnimation) return m().dialogCharacterAnimation(animation); // OG-491
        if (opcode() == 56 && animation == -1) return; // part of clearDialogue
        unbound("AnimObject::SetAnim 0x003493d9 (cinematicCharacterAnimation)");
    }

    // ---- Weapons / items / factions / achievements / controls ----
    int32_t unlockWeapon(int32_t) override { unbound("WeaponManager::unlockWeapon 0x00331665"); }
    int32_t weaponLimitedTo(int32_t) override
    {
        return need(m().weaponManagerLimit, "WeaponManager::getWeaponLimitedTo 0x003311d1")();
    }
    void placeItem(int32_t, const RetailScriptVec3&) override { unbound("Item::place 0x002fc5d1"); }
    void removeAllPlacedItems() override { unbound("Item::removeAllPlacedItems 0x002fc425"); }
    void setFactionAsEnemy(int32_t faction) override
    {
        // OG-181: Factions::setFactionAsEnemy on the ONE application table (an index outside 0..5
        // throws, see retail_factions.h).
        if (!t().factions) unbound("Factions::setFactionAsEnemy 0x002fbfcd");
        t().factions->setFactionAsEnemy(faction);
    }
    void recordEndChapter() override
    {
        need(m().recordChapterEnd, "AchievementManager::recordEndChapter 0x00345a21")();
    }
    void controlLock() override
    {
        if (!need(m().controlsLocked, "CControlManager::lock 0x0032d1bd (controlsLocked)")())
            unbound("CControlManager::lock 0x0032d1bd");
    }
    void controlUnlock() override
    {
        if (need(m().controlsLocked, "CControlManager::unlock 0x0032d445 (controlsLocked)")())
            unbound("CControlManager::unlock 0x0032d445");
    }
    uint32_t lrand48() override { unbound("lrand48"); }
    void raiseNpcDespawn(Object) override { unbound("EventManager::raise(EvNPCDespawn) 0x0035494d"); }
    void refreshEvents() override
    {
        e.fusedCommand.reset();
        if (!c.refreshEvents || !*c.refreshEvents) unbound("EventManager::refresh 0x003548d9");
        (*c.refreshEvents)();
    }

    // ---- Sound ----
    void soundStop(int32_t sound, int32_t a, int32_t fadeMs) override
    {
        if (a != -1 || fadeMs != 0) unbound("SoundManager::stop 0x00353375 (fade)");
        // PlayMusic (62) stops 25 and 14 before its priority loop; the native priority cue does both.
        if (opcode() == 62 && (sound == 25 || sound == 14)) return;
        audio("SoundManager::stop 0x00353375")({0, static_cast<uint32_t>(sound), CityAudioAction::stop});
    }
    void setSoundUnknown140(bool value) override { e.fields.soundUnknown140 = value; }
    void soundPlayEx(int32_t sound, bool loop, float volume, int32_t fadeMs, bool flag, float pitch) override
    {
        if (!e.fields.soundUnknown140 || loop || volume != 1.0f || fadeMs != 0 || !flag || pitch != 1.0f)
            unbound("SoundManager::playEx 0x00352b69");
        audio("SoundManager::playEx 0x00352b69")({0, static_cast<uint32_t>(sound), CityAudioAction::playOnce});
    }
    void soundPlayPriority(int32_t sound, bool flag) override
    {
        if (!flag) unbound("SoundManager::playPriorityAudio 0x003537cd");
        audio("SoundManager::playPriorityAudio 0x003537cd")(
            {0, static_cast<uint32_t>(sound), CityAudioAction::playPriorityLoop});
    }

    // ---- Wanted level ----
    // OG-121: with RetailMissionHooks::wanted set, the calls reach the one WantedLevelManager.
    int32_t wantedLevel() override
    {
        if (auto* w = m().wanted) return w->level();
        return need(m().wantedLevel, "WantedLevelManager +8")();
    }
    void setWantedLevel(int32_t value) override { wanted("WantedLevelManager +8 store").manager().level = value; }
    void processWantedLevel() override
    {
        auto& w = wanted("WantedLevelManager::_processWantedLevel 0x00342e05");
        w.manager().processWantedLevel(w.host());
    }
    void storeWantedLevel() override { wanted("WantedLevelManager::storeWantedLevel 0x00342a5d").manager().storeWantedLevel(); }
    void resetWantedLevel() override { wanted("WantedLevelManager::resetWantedLevel 0x00342f7d").resetWantedLevel(); }
    void lockWantedLevel(int32_t value) override { wanted("WantedLevelManager::lock 0x00342a71").manager().lock(value); }
    void unlockWantedLevel() override { wanted("WantedLevelManager::unlock 0x00342a81").manager().unlock(); }
    void restoreWantedLevel() override
    {
        auto& w = wanted("WantedLevelManager::restoreWantedLevel 0x00342f4d");
        w.manager().restoreWantedLevel(w.host());
    }

    // ---- Race ----
    // No native Race exists and every callee that starts one (ready/go/addOpponent/
    // setPlayerPath) is unbound, so Race::getState is always its idle state 0.
    int32_t raceState() override { return 0; }
    void raceReset() override { unbound("Race::reset 0x003386c9"); }
    bool raceEvaluate() override { unbound("Race::evaluate 0x00338891"); }
    bool racePlayerWinner() override { unbound("Race::isPlayerWinner 0x00338639"); }
    void raceReady() override { unbound("Race::ready 0x00338651"); }
    void raceGo() override { unbound("Race::go 0x00338659"); }
    void raceSetPlayerPath(Object) override { unbound("Race::setPlayerPath 0x0033875d"); }
    void raceAddOpponent(Object, Object, float) override { unbound("Race::addOpponent 0x003387f9"); }

    // ---- Mission and ScriptManager world state ----
    int32_t missionState() override
    {
        if (auto* mission = lifecycle()) return mission->getState();
        return need(m().missionState, "Mission::getState 0x00335c99")();
    }
    int32_t missionLastObjectiveText() override
    {
        if (auto* mission = lifecycle()) return mission->getLastObjectiveText();
        return missionText("Mission::getLastObjectiveText 0x00335c35").lastObjectiveText;
    }
    void missionUpdate(int32_t elapsed) override
    {
        if (auto* mission = lifecycle()) return mission->update(*m().missionHost, elapsed);
        // Mission::update in state 0 changes no state outside Mission's own text field.
        if (missionState() == 0) return;
        unbound("Mission::update 0x003365f1");
    }
    void missionIdle() override
    {
        if (auto* mission = lifecycle()) return mission->idle(*m().missionHost);
        unbound("ScriptManager::missionIdle 0x0033d2e1");
    }
    void missionStart(int32_t id, int32_t duration) override
    {
        if (auto* mission = lifecycle()) {
            // ScriptManager::missionStart 0x0033e8e9 -> Mission::start 0x3363d1; the native
            // startMission hook, when bound, presents the started mission.
            if (mission->start(*m().missionHost, id, duration) && m().startMission)
                m().startMission(static_cast<uint32_t>(id), duration);
            return;
        }
        const auto& start = need(m().startMission, "ScriptManager::missionStart 0x0033e8e9");
        // Mission::start 0x3363d1 resets lastObjectiveText for a valid mission; the native
        // startMission hook owns the rest of the start.
        if (t().missionText && id >= 0) t().missionText->lastObjectiveText = -1;
        start(static_cast<uint32_t>(id), duration);
    }
    void missionObjective(int32_t text, bool silent) override
    {
        // ScriptManager::missionObjective 0x0033e8d5 -> Mission::objective 0x3363bd.
        if (auto* mission = lifecycle()) {
            if (!silent && m().showObjective) m().showObjective(static_cast<uint32_t>(text));
            mission->objective(*m().missionHost, text, silent);
            return;
        }
        auto& state = missionText("Mission::objective 0x003363bd");
        state.lastObjectiveText = text;
        if (silent) return;
        // The native objective presentation, then Mission::message(id).
        need(m().showObjective, "ScriptManager::missionObjective 0x0033e8d5")(static_cast<uint32_t>(text));
        missionMessage(text);
    }
    void missionMessage(int32_t id) override
    {
        // ScriptManager::message 0x0033e8c1 -> Mission::message 0x336345.
        if (auto* mission = lifecycle()) return mission->message(*m().missionHost, id);
        retailMissionMessage(missionText("Mission::message 0x00336345"), id, [&] {
            // SoundManager +140 = true; playEx(224, 0, false, 1.0f, 0, true, 1.0f, 0); +140 = false.
            audio("Mission::message 0x00336345 (SoundManager::playEx 224)")({0, 224u, CityAudioAction::playOnce});
        });
    }
    void missionOver() override
    {
        if (auto* mission = lifecycle()) {
            // ScriptManager::missionOver 0x0033e889: Mission::end, then bIsInCutscene = false.
            const bool ended = mission->end(*m().missionHost);
            m().missionHost->clearInCutscene();
            if (ended && m().finishMission) m().finishMission();
            return;
        }
        need(m().finishMission, "ScriptManager::missionOver 0x0033e889")();
    }
    void missionFail() override
    {
        if (auto* mission = lifecycle()) return mission->fail(*m().missionHost);
        unbound("ScriptManager::missionFail 0x0033e8ad");
    }
    void missionClearConditions() override
    {
        // OG-147: ScriptManager::missionClearConditions 0x0033e855 -> Mission::clearConditions
        // 0x335c65, whose deletes reach the conditions through the host (RetailMissionConditionSlots).
        if (!m().conditions) unbound("ScriptManager::missionClearConditions 0x0033e855");
        // OG-149: with the Mission bound, retailMissionClearConditions is the one clear path.
        if (auto* mission = lifecycle()) return retailMissionClearConditions(*mission, *m().missionHost, *m().conditions);
        m().conditions->clear();
    }
    void missionResumeFadeOut() override
    {
        e.fields.missionSkipFade = false;
        if (auto* mission = lifecycle()) mission->resumeFadeOut();
    }
    void missionSkipFadeOut() override
    {
        e.fields.missionSkipFade = true;
        if (auto* mission = lifecycle()) mission->skipFadeOut();
    }
    void missionRegisterCondition(const RetailScriptCondition& condition) override
    {
        if (!m().conditions) unbound("ScriptManager::missionRegisterCondition 0x0033e869");
        if (condition.kind == RetailScriptCondition::Kind::driveWell) return registerDriveWell(condition);
        if (condition.kind == RetailScriptCondition::Kind::setUsUpTheBomb) return registerSetUsUpTheBomb(condition);
        if (auto* mission = lifecycle()) {
            // OG-147: ScriptManager::missionRegisterCondition 0x0033e869 -> Mission::registerCondition
            // 0x335c4d. A ninth condition is not stored (the original leaks the object), so it is
            // not added to the list either; slot i stays list entry i (OG-149: retailMissionRegisterCondition).
            retailMissionRegisterCondition(*mission, *m().conditions, raw());
            return;
        }
        if (!m().conditions->apply(raw())) unbound("ScriptManager::missionRegisterCondition 0x0033e869");
    }
    int32_t cinematicState() override
    {
        return static_cast<int32_t>(need(m().cinematicPhase, "ScriptManager +16 cinematicState")());
    }
    void setManagerState(int32_t state) override
    {
        const auto& set = need(m().setCinematicPhase, "ScriptManager::setState 0x0033f1ed");
        const bool skipping = e.machine->areBlockingCommandsSkipped();
        // ScriptManager::setState State3/State6: a skipped cutscene resumes blocking commands.
        if ((state == 3 || state == 6) && e.fields.cutsceneSkipped) {
            e.machine->resumeBlockingCommands();
            e.fields.cutsceneSkipped = false;
        }
        set(cinematicPhaseOf(state), skipping);
    }
    bool tutorialsEnabled() override { return need(m().tutorialsEnabled, "ScriptManager +78 tutorials enabled")(); }
    bool screenPressed() override
    {
        if (opcode() == 56 && m().screenPressed) return m().screenPressed(); // OG-491: ScriptManager +24
        unbound("ScriptManager::checkScreenPress 0x0033f4c9");
    }
    void moveObject(Object object, Object target) override
    {
        // OG-646: the Player's own branch (0x33f182: teleportTo, or the seat in a vehicle target).
        if (object == player() && t().movePlayer) t().movePlayer(name(target));
        else
            need(m().placeActor, "ScriptManager::moveObject 0x0033f0f9 (placeActor)")(
                {CityScriptActorAction::moveTo, name(object), name(target)});
        // ScriptManager::moveObject seats the player in a vehicle target and stores it as +312
        // (ScriptManager.cpp:1894); the placement itself is the native placeActor.
        if (object == player() && t().player && objectCategory(target) == 3) t().player->nearVehicle = playerObjectWord(name(target));
    }
    void displayOnMinimap(Object object, bool visible, bool) override
    {
        const auto& target = name(object);
        const auto op = opcode();
        // OG-293: WaitEscape's marker on its target (shown while hidden, hidden at the release). A
        // Script::rewind of a WaitEscape left mid-wait (mission failure) stays unbound below.
        if (op == 101) {
            need(t().playbackDisplayOnMinimap, "ScriptManager::displayOnMinimap 0x0033e975 (playbackDisplayOnMinimap)")(
                target, visible);
            return;
        }
        // The markers of these objects belong to the hook that enable/showHighlight reached.
        if (contains(e.activeCheckpoints, target)) return;
        if ((op == 89 || op == 105) && visible == contains(e.trackedVehicles, target)) return;
        if (op == 87 && visible && m().markLockTarget) return;
        if (op == 108 && m().markLockTarget) return;
        if (op == 87 && !visible && m().clearKilledTarget) return;
        // Hiding the marker of a checkpoint already disabled, or of a vehicle already untracked,
        // in the same release (rewind, checkpoint skip/release).
        if (!visible && (op == -1 || op == 64 || op == 105) && !contains(e.trackedVehicles, target)) return;
        unbound("ScriptManager::displayOnMinimap 0x0033e975");
    }
    void saveGame() override
    {
        if (!c.saveGame || !*c.saveGame) unbound("ScriptManager::saveGame 0x0033e8fd");
        (*c.saveGame)();
    }

private:
    RetailScriptExecution& e;
    const RetailScriptExecution::Call& c;
    std::optional<uint32_t> lastPlayerFlags;

    // OG-175: the genuine Vehicle (RetailVehicle) behind a script vehicle name, through
    // RetailTravelHooks::driveWellVehicle; unbound when the hook is unset or the name has no RetailVehicle.
    RetailDriveWellVehicle& retailVehicle(Object vehicle, const char* callee)
    {
        const std::string& car = name(vehicle);
        const std::string where = std::string(callee) + " (RetailTravelHooks::driveWellVehicle)";
        if (auto* found = need(t().driveWellVehicle, where.c_str())(car)) return *found;
        unbound((std::string(callee) + ": " + car + " is not a RetailVehicle").c_str());
    }

    // OG-166: Script opcode 72 DriveWell 0x0033a76c: `new MissionConditionDriveWell(vehicle)` 0x00337151
    // over the player's vehicle, then ScriptManager::missionRegisterCondition 0x0033e869 ->
    // Mission::registerCondition 0x00335c4d. The ctor runs first (it reads the Vehicle health and
    // WantedLevelManager +8 and shows the spy gauge); a ninth condition is dropped from the Mission and
    // the list, like the other kinds (the original leaks that object without its destructor).
    void registerDriveWell(const RetailScriptCondition& condition)
    {
        const std::string car = name(condition.target);
        auto* vehicle = &retailVehicle(condition.target, "MissionConditionDriveWell(Vehicle*) 0x00337151");
        const auto& wantedState = wanted("WantedLevelManager +8 (MissionConditionDriveWell ctor 0x00337151)");
        auto& hud = spyGauge("CHudManager +152 SpyGauge (MissionConditionDriveWell ctor 0x00337151)");
        RetailDriveWellSlot slot(*vehicle, wantedState, hud, m().driveWellLog);
        if (auto* mission = lifecycle()) {
            retailMissionRegisterCondition(*mission, *m().conditions, std::move(slot), car, -1);
            return;
        }
        m().conditions->add(std::move(slot), car, -1);
    }

    // OG-265: Script opcode 74 SetUsUpTheBomb 0x0033a6f0: `new MissionConditionSetUsUpTheBomb(duration,
    // vehicle)` 0x00337bc9 over the named Vehicle (the VM tests s_type == 3), then
    // ScriptManager::missionRegisterCondition 0x0033e869. Its evaluate 0x00337b65 explodes that Vehicle
    // through Vehicle::explode 0x003130a1 = RetailMissionHooks::explodeVehicle, copied here because the
    // condition outlives this script call; unbound, nothing is registered.
    void registerSetUsUpTheBomb(const RetailScriptCondition& condition)
    {
        const std::string car = name(condition.target);
        auto explode = need(m().explodeVehicle,
                            "Vehicle::explode 0x003130a1 (MissionConditionSetUsUpTheBomb(int, Vehicle*) 0x00337bc9)");
        RetailSetUsUpTheBomb bomb(condition.first, [explode, car] { explode(car); });
        if (auto* mission = lifecycle()) {
            retailMissionRegisterCondition(*mission, *m().conditions, std::move(bomb), car, -1);
            return;
        }
        m().conditions->add(std::move(bomb), car, -1);
    }

    const RetailMissionHooks& m() const { return c.mission ? *c.mission : noMissionHooks; }
    // OG-242: Application::GetHudManager()'s +152 SpyGauge as RetailMissionConditions::bindSpyGauge holds it.
    RetailSpyGaugeHud& spyGauge(const char* callee) const
    {
        auto* hud = m().conditions ? m().conditions->spyGaugeHud() : nullptr;
        if (!hud) unbound((std::string(callee) + " (RetailMissionConditions::bindSpyGauge)").c_str());
        return *hud;
    }
    RetailWantedState& wanted(const char* callee) const
    {
        if (!m().wanted) unbound(callee);
        return *m().wanted;
    }
    RetailMission* lifecycle() const { return m().mission && m().missionHost ? m().mission : nullptr; }
    RetailMissionTextState& missionText(const char* callee) const
    {
        if (!t().missionText) unbound(callee);
        return *t().missionText;
    }
    RetailPlayerScriptState& playerState(const char* callee) const
    {
        if (!t().player) unbound((std::string(callee) + " store").c_str());
        return *t().player;
    }
    // OG-255: the +312 / +368 words are the object identities, not names (retail_player_object_word.h).
    RetailPlayerObjectWord playerObjectWord(const std::string& object) const
    {
        return need(t().playerObjectWord, "PlayerTest +312 / +368 object word")(object);
    }
    const RetailScriptObjectRecord* record(Object object) const
    {
        return t().objects ? t().objects->find(name(object)) : nullptr;
    }
    const RetailScriptCheckpointFields& checkpoint(Object object, const char* callee) const
    {
        const auto* found = record(object);
        if (!found || !found->checkpoint) unbound(callee);
        return *found->checkpoint;
    }
    const RetailTravelHooks& t() const { return c.travel ? *c.travel : noTravelHooks; }
    static bool contains(const std::vector<std::string>& list, const std::string& value)
    {
        return std::find(list.begin(), list.end(), value) != list.end();
    }
    static void erase(std::vector<std::string>& list, const std::string& value)
    {
        list.erase(std::remove(list.begin(), list.end(), value), list.end());
    }
    static RetailScriptVec3 nan3()
    {
        const float n = std::numeric_limits<float>::quiet_NaN();
        return {n, n, n};
    }
    Object handle(const std::string& objectName)
    {
        const auto it = std::find(e.objectNames.begin(), e.objectNames.end(), objectName);
        if (it != e.objectNames.end()) return static_cast<Object>(it - e.objectNames.begin()) + 1;
        e.objectNames.push_back(objectName);
        return static_cast<Object>(e.objectNames.size());
    }
    const std::string& name(Object object) const
    {
        if (object == 0 || object > e.objectNames.size())
            throw RetailScriptError("Script host received an unknown or null object.");
        return e.objectNames[object - 1];
    }
    const RetailScriptCommand* command() const
    {
        return e.executing ? e.machine->peekCommand(*e.executing, 0) : nullptr;
    }
    int32_t opcode() const
    {
        const auto* current = command();
        return current ? current->opcode : -1;
    }
    const CityScriptCommand& raw() const
    {
        const auto* current = command();
        if (!current) throw RetailScriptError("Script host call outside a command needs its record.");
        return e.program.at(*e.executing).at(current->sourceIndex);
    }
    bool fusedOpcode() const
    {
        switch (opcode()) {
        case 21: case 25: case 26: case 29: case 34: case 35: case 46: return true;
        default: return false;
        }
    }
    bool fusedCommandDone() const
    {
        return e.executing && e.fusedCommand &&
               *e.fusedCommand == std::pair<uint32_t, int32_t>{*e.executing, e.machine->commandIndex(*e.executing)};
    }
    bool fuse()
    {
        if (fusedCommandDone()) return false;
        e.fusedCommand = std::pair<uint32_t, int32_t>{*e.executing, e.machine->commandIndex(*e.executing)};
        return true;
    }
    RetailScriptObjectMotion motion(Object object, const char* callee)
    {
        return need(m().objectMotion, callee)(name(object));
    }
    // OG-293: the native playback's state of a LevelObject it holds without a RetailLevelObject.
    std::optional<RetailPlaybackObject> playbackObject(Object object) const
    {
        return t().playbackObject ? t().playbackObject(name(object)) : std::nullopt;
    }
    void playbackHighlight(Object object, int32_t id)
    {
        // LevelObject::showHighlight 0x316d09: WaitEscape shows icon 0 and hides with -1 only.
        if (id != 0 && id != -1)
            unbound(("LevelObject::showHighlight 0x00316d09 icon " + std::to_string(id) + " (playbackShowHighlight)").c_str());
        need(t().playbackShowHighlight, "LevelObject::showHighlight 0x00316d09 (playbackShowHighlight)")(name(object), id);
    }
    Object occupiedVehicle()
    {
        const auto vehicleName = need(t().occupiedVehicle, "Character::getVehicle 0x002f1459 (occupiedVehicle)")();
        return vehicleName.empty() ? 0 : handle(std::string(vehicleName));
    }
    void track(const std::string& target, bool on)
    {
        const bool tracked = contains(e.trackedVehicles, target);
        if (on == tracked) return;
        need(t().trackVehicle, "LevelObject::showHighlight 0x00316d09 (trackVehicle)")(target, on);
        if (on) e.trackedVehicles.push_back(target);
        else erase(e.trackedVehicles, target);
    }
    void moveActor(int32_t expected, const char* callee)
    {
        if (opcode() != expected) unbound(callee);
        if (fuse()) need(m().actorMove, callee)(decodeCityScriptActorMovement(raw()));
    }
    void attack()
    {
        if (fuse()) need(m().actorAttack, "NPC::attackTarget 0x002fe339 (actorAttack)")(decodeCityActorAttack(raw()));
    }
    void tagForKill(Object object, bool tag, const char* callee)
    {
        const auto& target = name(object);
        // NPC/Vehicle::tagForKill set or clear one flag bit; the count lives in the VM.
        if (tag) {
            need(m().tagKillTarget, callee)(target);
            if (!contains(e.taggedTargets, target)) e.taggedTargets.push_back(target);
        } else {
            need(m().clearKilledTarget, callee)(target);
            erase(e.taggedTargets, target);
        }
    }
    const std::function<void(const CityAudioCue&)>& audio(const char* callee) const
    {
        if (!c.playAudio || !*c.playAudio) unbound(callee);
        return *c.playAudio;
    }
};

RetailScriptExecution::RetailScriptExecution(CityScriptProgram source)
    : program(std::move(source)), machine(std::make_unique<RetailScriptVm>(decodeRetailScriptProgram(program)))
{
}

RetailScriptExecution::~RetailScriptExecution() = default;
RetailScriptExecution::RetailScriptExecution(RetailScriptExecution&&) noexcept = default;
RetailScriptExecution& RetailScriptExecution::operator=(RetailScriptExecution&&) noexcept = default;

RetailScriptState RetailScriptExecution::state(uint32_t id) const
{
    if (id >= machine->scriptCount()) throw std::out_of_range("Invalid retail script index.");
    return static_cast<RetailScriptState>(machine->state(id));
}

template <class F> void RetailScriptExecution::withHost(const Call& call, F&& body)
{
    // OG-702: the scripts of a world session hold the objects of its K33 facade, the VM's owner. The hook host below
    // knows none of them ("Script host received an unknown or null object." for the checkpoint a frozen script waits
    // at), so an owned VM runs on its owner, and hooks passed for it would be ignored.
    if (auto* const owner = machine->owner()) {
        if (call.travel || call.mission || call.playAudio || call.refreshEvents || call.saveGame)
            throw RetailScriptError("Script hooks passed to a Script VM that runs on its owner.");
        body(*owner);
        return;
    }
    RetailMissionScriptHost host(*this, call);
    // OG-280b: a call that a script command reaches inside another call must leave the outer host bound for the rest
    // of the loop, so the previous binding is restored, not cleared.
    auto* const previous = machine->boundHost();
    machine->bind(&host);
    struct Unbind {
        RetailScriptExecution& owner;
        RetailScriptHost* previous;
        ~Unbind()
        {
            owner.machine->bind(previous);
            owner.executing.reset();
            owner.fusedCommand.reset();
        }
    } guard{*this, previous};
    try {
        body(static_cast<RetailScriptHost&>(host));
    } catch (const RetailScriptError& error) {
        // Name the command that reached the host method.
        std::string where;
        if (executing) {
            where = " [script " + std::to_string(*executing);
            if (const auto* command = machine->peekCommand(*executing, 0))
                where += " opcode " + std::to_string(command->opcode) + " record " + std::to_string(command->sourceIndex);
            where += "]";
        }
        if (where.empty() || std::string_view(error.what()).find(" [script ") != std::string_view::npos) throw;
        throw RetailScriptError(error.what() + where);
    }
}

int32_t RetailScriptExecution::reset(int32_t playerContext, bool restoringSave,
                                     std::optional<uint32_t> startScript, const RetailTravelHooks* travel)
{
    // The original resetGame with an id outside 0..+8 locks every script and starts none (+0x5c
    // stays 0); no caller passes one, so the port throws (SCRIPT_VM.md "resetGame and loadGame").
    if (startScript && *startScript >= machine->scriptCount()) throw std::out_of_range("Invalid startup script index.");
    Call call;
    call.playerContext = playerContext;
    call.travel = travel;
    // ScriptManager::resetGame 0x0033ed95: opcode-4 roots start only on an ordinary new game.
    int32_t started = 0;
    withHost(call, [&](RetailScriptHost&) {
        started = machine->resetScripts(restoringSave, startScript ? static_cast<int32_t>(*startScript) : -1);
    });
    taggedTargets.clear();
    blockingTutorial.reset();
    return started;
}

void RetailScriptExecution::unlock(uint32_t id, int32_t context, int32_t playerContext)
{
    if (id >= machine->scriptCount()) throw std::out_of_range("Invalid retail script index.");
    Call call;
    call.playerContext = playerContext;
    withHost(call, [&](RetailScriptHost&) { machine->setState(id, RetailScriptVm::State::running, context); });
}

void RetailScriptExecution::unlockFrozenScripts(int32_t playerContext)
{
    Call call;
    call.playerContext = playerContext;
    withHost(call, [&](RetailScriptHost&) { machine->unlockFrozenScripts(); });
}

void RetailScriptExecution::freezeRunningScripts(std::optional<uint32_t> except, int32_t context,
                                                 int32_t playerContext)
{
    Call call;
    call.playerContext = playerContext;
    withHost(call, [&](RetailScriptHost&) { machine->freezeRunningScripts(except, context); });
}

// ---------------------------------------------------------------- OG-183: Continue on the CityRender start
namespace {
// The CityRender callees recorded in RetailCheckpointGame::cityCalls (OG-474: requireCheckpointResetState checks
// each against the CityRender state).
constexpr const char* moveIdleCall = "PlayerTest setAnimation(\"move_idle\")";
constexpr const char* missionIdleCall = "ScriptManager::missionIdle 0x33d2e1";
constexpr const char* objectListCall = "GameObjectManager::GetFirst(s_gom, 0) 0x314ff5";
constexpr const char* maxHealthCall = "PlayerTest +0xe0 = getMaxHealth()";
constexpr const char* unarmedCall = "PlayerTest::switchWeapon(true) 0x3016b5";
constexpr const char* wantedLevelCall = "WantedLevelManager +8 = 0";
constexpr const char* processWantedCall = "WantedLevelManager::_processWantedLevel 0x342e05";
constexpr const char* resetMissionStatCall = "AchievementManager::resetNumMissionStat 0x344ff1";

// ScriptManager::loadGame 0x33ef25's ScriptManager / WantedLevelManager callees (RetailScriptGameManager)
// on the CityRender start: the Script table is `scripts`.
class CheckpointScriptManager final : public RetailScriptGameManager {
public:
    CheckpointScriptManager(RetailScriptExecution& scripts, RetailSavedStateTarget& save,
                            std::vector<std::string>& calls)
        : scripts(scripts), save(save), calls(calls)
    {
    }
    // ScriptManager::missionIdle 0x33d2e1 (Mission::idle 0x3365a5 when +0x3c is set): CityRender's mission state.
    void missionIdle() override { calls.push_back(missionIdleCall); }
    // WantedLevelManager::getInstance 0x2dba05 ()->+8 = level, then _processWantedLevel 0x342e05: CityRender's wanted.
    void setWantedLevel(int32_t level) override
    {
        calls.push_back("WantedLevelManager +8 = " + std::to_string(level));
    }
    void processWantedLevel() override { calls.push_back(processWantedCall); }
    // The resetGame Script loop (retailResetGameScriptLoop through RetailScriptVm::resetScripts): every script
    // locked, so no restored script survives it. resetGame's two callers pass -1.
    int32_t resetScripts(bool skipAutomaticScripts, int32_t scriptId) override
    {
        save.state.completedScripts.clear();
        return scripts.reset(save.playerContext(), skipAutomaticScripts,
                             scriptId == -1 ? std::nullopt
                                            : std::optional<uint32_t>(static_cast<uint32_t>(scriptId)));
    }
    // ScriptManager::findScript 0x33d021: `+8 > id ? scripts[id] : NULL` (signed compare, ble 0x33d030); the
    // loaded scripts are non-null. A negative id reads before the Script array in the original.
    bool findScript(int32_t id) override
    {
        if (id < 0)
            throw RetailSaveError("ScriptManager::findScript 0x0033d021: script ID " + std::to_string(id) +
                                  " reads before the script table.");
        return id < static_cast<int32_t>(scripts.vm().scriptCount());
    }
    // Script::setState(2, context) 0x33922d, reading PlayerTest +0x1ac as the model holds it; the restored
    // script is also recorded in the saved state (completedScripts, for the production handoff).
    void completeScript(int32_t id, int32_t context) override
    {
        scripts.unlock(static_cast<uint32_t>(id), context, save.playerContext());
        save.completeScript(id, context);
    }

private:
    RetailScriptExecution& scripts;
    RetailSavedStateTarget& save;
    std::vector<std::string>& calls;
};

std::optional<bool>& savedFlag(RetailSavedState& state, RetailSaveFlag flag)
{
    switch (flag) {
    case RetailSaveFlag::callContactTutorial: return state.callContactTutorial;
    case RetailSaveFlag::wantedTutorial: return state.wantedTutorial;
    case RetailSaveFlag::deathCutscene: return state.deathCutscene;
    case RetailSaveFlag::bustedCutscene: return state.bustedCutscene;
    case RetailSaveFlag::failedMissionCutscene: return state.failedMissionCutscene;
    case RetailSaveFlag::cameraTutorial: return state.cameraTutorial;
    case RetailSaveFlag::sniperTutorial: return state.sniperTutorial;
    }
    throw std::invalid_argument("No tutorial / cutscene static has save block " +
                                std::to_string(static_cast<int32_t>(flag)) + '.');
}

// ScriptManager::loadGame / resetGame's other callees on the CityRender start (RetailScriptGameWorld).
class CheckpointScriptWorld final : public RetailScriptGameWorld {
public:
    CheckpointScriptWorld(const SaveBytes& file, RetailSavedStateTarget& save, RetailCheckpointGame& game)
        : file(file), save(save), game(game)
    {
    }
    // GameObjectManager::GetFirst(s_gom, 0) 0x314ff5: the CityRender start holds no GameObjectManager list;
    // restoreOpeningCheckpoint resets the level objects it stages itself (the Shop +0x68, the markers).
    RetailScriptObject firstGameObject() override
    {
        game.cityCalls.push_back(objectListCall);
        return 0;
    }
    RetailScriptObject nextGameObject(RetailScriptObject) override { throw emptyList("LevelObject +0xc"); }
    int32_t objectCategory(RetailScriptObject) override { throw emptyList("LevelObject::s_type"); }
    void displayOnMinimap(RetailScriptObject, bool, bool) override
    {
        throw emptyList("ScriptManager::displayOnMinimap 0x33e975");
    }
    void setSceneNodeVisible(RetailScriptObject, bool) override { throw emptyList("ISceneNode::setVisible"); }
    void shopLock(RetailScriptObject) override { throw emptyList("Shop::lock 0x306341"); }
    // PlayerTest +0xe0 = (+4)->getMaxHealth() (vt+0x4c): one recorded store (CityPlayback{} starts at full
    // health); the model has no PlayerTest, so the value it passes is not a health.
    int32_t playerMaxHealth() override { return 0; }
    void setPlayerHealth(int32_t) override { game.cityCalls.push_back(maxHealthCall); }
    // PlayerTest::setCash(0) 0x300ded: the saved cash returns to its reset value.
    void setPlayerCash(int32_t cash) override
    {
        if (cash != 0) throw std::logic_error("ScriptManager::resetGame stores only cash 0.");
        save.state.cash.reset();
    }
    void playerSwitchWeapon(bool unarmed) override
    {
        game.cityCalls.push_back(std::string("PlayerTest::switchWeapon(") + (unarmed ? "true" : "false") +
                                 ") 0x3016b5");
    }
    // PlayerTest +0x1fc[+0x1ac] = 0: the active context's saved armor returns to its reset value.
    void setPlayerActiveContextArmor(int32_t value) override
    {
        if (value != 0) throw std::logic_error("ScriptManager::resetGame stores only armor 0.");
        save.state.armor.at(static_cast<size_t>(save.playerContext())).reset();
    }
    // The `strb` stores of the tutorial / cutscene statics: false is their reset value.
    void setFlag(RetailSaveFlag flag, bool value) override
    {
        if (value) throw std::logic_error("ScriptManager::resetGame clears the tutorial / cutscene statics.");
        savedFlag(save.state, flag).reset();
    }
    void lockAllWeapons() override { save.lockAllWeapons(); } // WeaponManager::lockAllWeapons 0x3319a1
    void resetNumMissionStat() override
    {
        game.cityCalls.push_back(resetMissionStatCall);
    }
    // (PlayerTest::GetPlayer() +4) vt+0x8c: CityPlayback{}'s player starts in its idle pose.
    void playerSetAnimation(const char* name, int32_t, bool, bool, bool) override
    {
        game.cityCalls.push_back(std::string("PlayerTest setAnimation(\"") + name + "\")");
    }
    // SaveGame::LoadAndApply(SaveGame::GetDefaultFilename()) 0x34425d over the opened checkpoint.
    bool loadAndApplySave(RetailSaveTarget& target) override
    {
        game.loaded = retailLoadAndApply(file, target);
        return game.loaded;
    }
    RetailSaveTarget& saveWorld() override { return save; }

private:
    static std::logic_error emptyList(const char* callee)
    {
        return std::logic_error(std::string(callee) + ": the CityRender start's GameObjectManager list 0 is empty.");
    }
    const SaveBytes& file;
    RetailSavedStateTarget& save;
    RetailCheckpointGame& game;
};
} // namespace

RetailCheckpointGame retailCheckpointLoadGame(const SaveBytes& file, RetailScriptExecution& scripts)
{
    RetailCheckpointGame game;
    RetailSavedStateTarget save(0); // PlayerTest +0x1ac: production's one context
    CheckpointScriptManager manager(scripts, save, game.cityCalls);
    CheckpointScriptWorld world(file, save, game);
    retailScriptManagerLoadGame(manager, world, game.unknown92, false);
    game.state = std::move(save.state);
    return game;
}

std::optional<RetailCheckpointGame> loadWindowsCheckpointGame(const ResourceFileSystem& files,
                                                              const CityScriptProgram& program)
{
    const auto file = readWindowsCheckpointBytes(files);
    if (!file) return std::nullopt; // FileStream::Exist false: the main menu offers no Continue
    RetailScriptExecution scripts(program);
    auto game = retailCheckpointLoadGame(*file, scripts);
    // OG-474: LoadAndApply returned false (an empty file or a block cut short): loadGame ran resetGame(false, -1),
    // a New Game, and nothing of the file is restored. Only a loaded save is checked.
    if (game.loaded) requireWindowsCheckpointState(game.state);
    return game;
}

void requireCheckpointResetState(const RetailCheckpointGame& game, const RetailCheckpointCityState& city)
{
    if (!game.loaded)
        throw std::logic_error("requireCheckpointResetState: LoadAndApply returned false, so Continue is a New Game "
                               "and restores no checkpoint.");
    const auto unmet = [](const std::string& call, const std::string& what) {
        throw std::logic_error("Continue: the CityRender state does not hold the reset value of the recorded " + call +
                               ": " + what + '.');
    };
    // The calls ScriptManager::loadGame 0x33ef25 made: setAnimation("move_idle") first, then the CityRender
    // callees of LoadAndApply's resetGame(true, -1) 0x33ed95, once each and in that order.
    const std::vector<std::string> expected{
        moveIdleCall, missionIdleCall, objectListCall, maxHealthCall, unarmedCall, wantedLevelCall,
        processWantedCall, resetMissionStatCall};
    if (game.cityCalls != expected) {
        std::string calls;
        for (const auto& call : game.cityCalls) calls += (calls.empty() ? "" : ", ") + call;
        throw std::logic_error("Continue: ScriptManager::loadGame 0x33ef25 reached the CityRender callees out of the "
                               "original order: [" + calls + "].");
    }
    const auto handoff = requireWindowsCheckpointHandoff(game.state);
    // The saved stat value LoadAndApply's block 8 left, after resetGame's 0.
    const auto savedStat = [&](int32_t id) {
        int32_t value = 0;
        for (const auto& stat : game.state.statUpdates)
            if (stat.first == id) value = stat.second;
        return value;
    };
    for (const auto& call : game.cityCalls) {
        if (call == moveIdleCall) {
            if (!city.playerOnFoot) unmet(call, "the player is not on foot in its idle pose");
        } else if (call == missionIdleCall) {
            // Mission::idle 0x3365a5: currentMissionId -1, the conditions cleared, state 0.
            if (city.missionState != 0 || city.missionId != -1 || city.missionConditions != 0)
                unmet(call, "a mission is running (state " + std::to_string(city.missionState) + ", mission " +
                                std::to_string(city.missionId) + ", " + std::to_string(city.missionConditions) +
                                " conditions)");
        } else if (call == objectListCall) {
            // Shop::lock 0x306341 on every list-0 Shop (resetGame 0x33edc8). OG-611: the weapon shop's lock stays
            // locked after every handoff: SaveGame::LoadAndApply restores no LevelObject flag (no block reaches a
            // LevelObject), and the only scripts that unlock it are script 18's 144 / 146, which a handoff past
            // script 18 never runs again (Script::finalize left it state 0, so block 15 does not restart it). The
            // stage (shopUnlocked) is script 18's progress: passed after any handoff past script 18
            // (activateRouteScriptEntrance at each handoff). No Shop is entered (+0x68).
            const bool unlocked = handoff != windowsOpeningCheckpointScript;
            if (city.shopUnlocked != unlocked || city.shopLockUnlocked || city.shopTriggered || city.shopOpen)
                unmet(call, std::string("the weapon shop stage is ") + (city.shopUnlocked ? "unlocked" : "locked") +
                                (city.shopLockUnlocked ? ", its Shop unlocked" : "") +
                                (city.shopTriggered ? ", triggered" : "") + (city.shopOpen ? ", open" : "") +
                                " after handoff " + std::to_string(handoff));
        } else if (call == maxHealthCall) {
            if (city.playerHealth != city.playerMaxHealth)
                unmet(call, "the player health is " + std::to_string(city.playerHealth) + " of " +
                                std::to_string(city.playerMaxHealth));
        } else if (call == unarmedCall) {
            // The CityRender player holds Fists alone (no WeaponManager): the original's switchWeapon(true) state, as
            // long as the save unlocks no other weapon the original player could switch to.
            for (const auto& [key, weapon] : game.state.weapons)
                if (weapon.id != 0 && !weapon.locked)
                    unmet(call, "the save unlocks weapon " + std::to_string(weapon.id) + " (context " +
                                    std::to_string(key.first) + "), and the CityRender player has Fists alone");
        } else if (call == wantedLevelCall || call == processWantedCall) {
            if (city.wantedLevel != 0 || city.wantedPursuit)
                unmet(call, "the wanted level is " + std::to_string(city.wantedLevel) +
                                (city.wantedPursuit ? " with cops pursuing" : ""));
        } else if (call == resetMissionStatCall) {
            // Stats 24 / 49 and achievements 0..5 cleared, then the save's blocks 8 / 16 applied again.
            if (!city.missionStats || !city.missionAchievements) continue; // no AchievementManager catalogue loaded
            const std::array<int32_t, 2> stats{24, 49};
            for (size_t i = 0; i < stats.size(); ++i)
                if ((*city.missionStats)[i] != savedStat(stats[i]))
                    unmet(call, "stat " + std::to_string(stats[i]) + " is " + std::to_string((*city.missionStats)[i]) +
                                    ", the save leaves " + std::to_string(savedStat(stats[i])));
            for (int32_t id = 0; id < 6; ++id) {
                const auto& saved = game.state.completedAchievements;
                const bool completed = std::find(saved.begin(), saved.end(), id) != saved.end();
                if ((*city.missionAchievements)[static_cast<size_t>(id)] != completed)
                    unmet(call, "achievement " + std::to_string(id) + " is " +
                                    ((*city.missionAchievements)[static_cast<size_t>(id)] ? "complete" : "not complete") +
                                    " against the save");
            }
        } else {
            throw std::logic_error("Continue: no production check for the recorded CityRender call " + call + '.');
        }
    }
}

std::vector<std::string> retailCheckpointFallbackUnmodelled(const RetailCheckpointGame& game)
{
    if (game.loaded)
        throw std::logic_error("retailCheckpointFallbackUnmodelled: LoadAndApply returned true, so no New Game ran.");
    const auto& state = game.state;
    const int32_t context = state.context.value_or(0);
    std::vector<std::string> unmodelled;
    for (const auto& [key, count] : state.ammo)
        if (count != 0)
            unmodelled.push_back("ammo type " + std::to_string(key.second) + " of context " + std::to_string(key.first) +
                                 ": " + std::to_string(count) + " (block 3)");
    for (const auto& [key, weapon] : state.weapons) {
        const bool unlocked = weapon.id != 0 && !weapon.locked;
        if (unlocked || weapon.clip > 0)
            unmodelled.push_back("weapon " + std::to_string(weapon.id) + " of context " + std::to_string(key.first) +
                                 (unlocked ? " unlocked" : " locked") + ", clip " + std::to_string(weapon.clip) + " of " +
                                 std::to_string(weapon.clipSize) + " (block 2)");
    }
    if (state.position)
        unmodelled.push_back("the respawn at the Respawn object nearest (" + std::to_string((*state.position)[0]) + ", " +
                             std::to_string((*state.position)[1]) + ", " + std::to_string((*state.position)[2]) +
                             ") (block 4)");
    if (context != 0) unmodelled.push_back("player context " + std::to_string(context) + " (block 12)");
    if (state.weaponLimit && *state.weaponLimit != -1)
        unmodelled.push_back("the weapon limit " + std::to_string(*state.weaponLimit) + " (block 13)");
    if (state.playerFlag383) unmodelled.push_back("PlayerTest +0x17f set (block 14)");
    for (size_t other = 0; other < state.armor.size(); ++other)
        if (static_cast<int32_t>(other) != context && state.armor[other].value_or(0) != 0)
            unmodelled.push_back("armor " + std::to_string(*state.armor[other]) + " of context " + std::to_string(other) +
                                 " (block 17)");
    for (const auto& [id, value] : state.statUpdates)
        if (id == 28 && value != 0)
            unmodelled.push_back("stat 28 keeps the bits lockAllWeapons' Weapon::lock clears (block 8)");
    return unmodelled;
}

void RetailScriptExecution::skipCutscene(RetailScriptHost& host)
{
    // ScriptManager::skipCutscene 0x0033d3f1 (hideSkipButton is the native skip button's).
    if (fields.cutsceneSkipped || !machine->isInCinematic()) return;
    machine->skipBlockingCommands();
    fields.cutsceneSkipped = true;
    host.missionUpdate(0);
}

bool RetailScriptExecution::resumeBlockingTutorial(const RetailMissionHooks* mission)
{
    // ScriptManager::pause 0x0033d105 while GSBlockingTutorial is on top; resume 0x0033cffd
    // when the player dismisses it.
    if (!blockingTutorial) return true;
    if (!mission || !mission->blockingTutorial) unbound("GSBlockingTutorial (blockingTutorial)");
    if (!mission->blockingTutorial(*blockingTutorial)) return false;
    blockingTutorial.reset();
    return true;
}

void RetailScriptExecution::pollTaggedKills(const RetailMissionHooks* mission)
{
    // NPC::die (NPC.cpp:676) / Vehicle (Vehicle.cpp:4132): a dead object with the tag bit
    // runs tagForKill(false) and ScriptManager::taggedKilled 0x0033cfed once. The native death
    // state is actorKilled.
    if (taggedTargets.empty()) return;
    if (!mission || !mission->actorKilled || !mission->clearKilledTarget)
        unbound("ScriptManager::taggedKilled 0x0033cfed (actorKilled/clearKilledTarget)");
    for (auto it = taggedTargets.begin(); it != taggedTargets.end();) {
        if (!mission->actorKilled(*it)) {
            ++it;
            continue;
        }
        mission->clearKilledTarget(*it);
        it = taggedTargets.erase(it);
        machine->taggedKilled();
    }
}

void RetailScriptExecution::reportFade(const RetailMissionHooks* mission)
{
    // ScriptManager::draw draws s_fadeIntensity clamped to 0..255; -999 draws nothing.
    const auto intensity = machine->manager().fadeIntensity;
    if (intensity == reportedFade) return;
    if (!mission || !mission->setFadeOpacity) unbound("ScriptManager::drawFade 0x0033d2f5 (setFadeOpacity)");
    reportedFade = intensity;
    mission->setFadeOpacity(static_cast<uint8_t>(intensity == -999 ? 0 : std::clamp(intensity, 0, 255)));
}

void RetailScriptExecution::tick(int32_t elapsedMs, int32_t playerContext,
    const std::function<bool(const CityScriptCommand&, int32_t)>&,
    const std::function<void()>& refreshEvents, const std::function<void()>& saveGame, bool skipBlockingCommands,
    const RetailTravelHooks* travel, const std::function<void(const CityAudioCue&)>& playAudio,
    const RetailMissionHooks* mission)
{
    const Call call{playerContext, travel, mission, &playAudio, &refreshEvents, &saveGame};
    withHost(call, [&](RetailScriptHost& host) {
        if (!resumeBlockingTutorial(mission)) return;
        pollTaggedKills(mission);
        if (skipBlockingCommands) skipCutscene(host);
        // ScriptManager::update checks the live state at each index, including changes made earlier in this tick.
        for (uint32_t id = 0; id < machine->scriptCount(); ++id) {
            if (machine->state(id) != RetailScriptVm::State::running) continue;
            executing = id;
            fusedCommand.reset();
            machine->execute(id, elapsedMs);
            executing.reset();
        }
        reportFade(mission);
    });
}

void RetailScriptExecution::execute(uint32_t id, int32_t elapsedMs, int32_t playerContext,
    const std::function<bool(const CityScriptCommand&, int32_t)>&,
    const std::function<void()>& refreshEvents, const std::function<void()>& saveGame, bool skipBlockingCommands,
    const RetailTravelHooks* travel, const std::function<void(const CityAudioCue&)>& playAudio,
    const RetailMissionHooks* mission)
{
    if (id >= machine->scriptCount()) throw std::out_of_range("Invalid retail script index.");
    const Call call{playerContext, travel, mission, &playAudio, &refreshEvents, &saveGame};
    withHost(call, [&](RetailScriptHost& host) {
        if (!resumeBlockingTutorial(mission)) return;
        pollTaggedKills(mission);
        if (skipBlockingCommands) skipCutscene(host);
        if (machine->state(id) == RetailScriptVm::State::running) {
            executing = id;
            fusedCommand.reset();
            machine->execute(id, elapsedMs);
            executing.reset();
        }
        reportFade(mission);
    });
}

namespace {
bool cinematicActive(RetailScriptManagerHost& world)
{
    // ScriptManager::isInCinematic 0x0033d04d.
    const auto state = world.cinematicState();
    return state == 1 || state == 3 || state == 2 || state == 4 || state == 6 || state == 5;
}
}

namespace {
// OG-711, a deliberate deviation (SCRIPT_VM.md "OG-711"): the failure scenes, script 90 (arrest) and 91 (death), are
// cinematics with one Dialog (56). When the player dies while 90 still runs, GSFailure::update 0x2e2168 starts 91, and
// rewindRunningScripts 0x33ec05 starts 90 over. Both Dialogs then store their own text in text slot 2 on every update,
// see the other's text and store theirs again (0x33ad44), so neither ends, and Revive::update 0x338c41 hides the skip
// button. The scene of the failure that has just happened stays; the older one ends. Before the rewind the older one is the
// scene that has run a command: GSFailure picks the new one from the Player (Character::isDead 0x2f1f1d, also while he is
// dying, 0x2000), not from s_failure, so a mission that fails while he is dying starts 91 with s_failure 1. When neither has
// run a command yet, s_failure decides.
std::optional<uint32_t> olderFailureScene(const RetailScriptVm& vm, int32_t failureFlags)
{
    constexpr uint32_t arrest = 90, death = 91;
    if (vm.scriptCount() <= death || vm.state(arrest) != RetailScriptVm::State::running ||
        vm.state(death) != RetailScriptVm::State::running)
        return std::nullopt;
    const bool arrestBegun = vm.commandIndex(arrest) > 0, deathBegun = vm.commandIndex(death) > 0;
    const bool arrestIsOlder = arrestBegun != deathBegun ? arrestBegun : (failureFlags & 4) != 0;
    return arrestIsOlder ? arrest : death;
}

// OG-747, a deliberate deviation (SCRIPT_VM.md "OG-747"): a child script that waits for its own child when the player fails,
// for example 84 (the end of a mission's scene) waiting for 80. rewindRunningScripts 0x33ec05 locks a running child, but it
// starts every waiting script again (0x33ec70) without a look at its parent, so 84 plays on its own beside the failure scene.
// Its CinematicEnd (16) ends the cinematic of that scene, whose Dialog then never sees a tap.
std::vector<uint32_t> waitingChildScripts(const RetailScriptVm& vm)
{
    std::vector<uint32_t> waiting;
    for (uint32_t id = 0; id < vm.scriptCount(); ++id)
        if (vm.state(id) == RetailScriptVm::State::waitingForChild && vm.parent(id)) waiting.push_back(id);
    return waiting;
}

bool failureSceneRuns(const RetailScriptVm& vm)
{
    constexpr uint32_t arrest = 90, death = 91;
    return vm.scriptCount() > death && (vm.state(arrest) == RetailScriptVm::State::running ||
                                        vm.state(death) == RetailScriptVm::State::running);
}

// ScriptManager::update's failure branch: rewindRunningScripts 0x33ec05, then OG-711's end of the older failure scene and
// OG-747's end of the children that the rewind started again beside a failure scene. The one body of both modes:
// RetailScriptManager::update and RetailScriptExecution::rewindRunningScripts (CityRender).
void rewindScriptsAfterFailure(RetailScriptVm& vm, int32_t failureFlags)
{
    const auto older = olderFailureScene(vm, failureFlags);
    const auto children = failureSceneRuns(vm) ? waitingChildScripts(vm) : std::vector<uint32_t>{};
    vm.rewindRunningScripts(); // it undoes the cinematic of the older scene, too
    if (older) vm.setState(*older, RetailScriptVm::State::locked, RetailScriptVm::anyContext);
    for (const auto id : children) vm.setState(id, RetailScriptVm::State::locked, RetailScriptVm::anyContext);
}
}

void RetailScriptExecution::rewindRunningScripts(int32_t failureFlags, int32_t playerContext,
                                                 const RetailTravelHooks* travel, const RetailMissionHooks* mission)
{
    const Call call{playerContext, travel, mission};
    withHost(call, [&](RetailScriptHost&) { rewindScriptsAfterFailure(*machine, failureFlags); });
}

void RetailScriptManager::update(RetailScriptVm& vm, RetailScriptManagerHost& world, int32_t elapsed)
{
    if (paused) return;

    if (world.vehicleNameAnimation() != -1) {
        nameTimer -= elapsed;
        if (!(nameTimer > 0 && !cinematicActive(world) && vm.manager().fadeIntensity <= 0)) {
            world.setText(0, -1);
            nameTimer = 0;
            world.setVehicleNameAnimation(-1);
        } else if (!world.vehicleNameAnimationOver()) {
            world.updateVehicleNameAnimation(elapsed);
        } else if (world.textId(0) == -1) {
            if (const auto text = world.playerVehicleNameText()) world.setText(0, *text);
        }
    }

    if (cinematicActive(world)) {
        world.setInCutscene();
        world.updateSkipButton();
        if (!world.skipButtonTouched()) world.checkScreenPress();
    }

    // The cinematic bar animations chosen by Dialog live in the VM's ScriptManager fields.
    const auto& fields = vm.manager();
    retailScriptManagerCinematicBarsStep(world, fields.unknown84, fields.unknown88, elapsed);

    if (!failureFlags) {
        const auto flags = world.playerFlags();
        if ((flags & 0x4000u) && !(flags & 0x2000u)) failureFlags |= 5;
        else if (world.missionState() == 6) failureFlags |= 1;
        else if (world.playerUnknown424()) failureFlags |= 2;
        if (failureFlags) world.enterFailure();
    } else {
        rewindScriptsAfterFailure(vm, failureFlags);
        failureFlags = 0;
    }

    if (!failureFlags) {
        world.missionUpdate(elapsed);
        vm.executeRunningScripts(elapsed);
    }

    if (world.hasNewCompletedAchievements() && !cinematicActive(world) && unknown104 <= 0) {
        world.showNextAchievement();
        unknown104 = 5000;
    }
    if (unknown104 > 0) {
        unknown104 -= elapsed;
        if (unknown104 <= 0 || cinematicActive(world)) {
            unknown104 = 0;
            world.hideAchievement();
        }
    }

    if (world.tutorialsEnabled() && world.menuDepth() <= 0 && !cinematicActive(world) &&
        (world.missionState() == 0 || world.missionState() == 4) && nameTimer <= 0 &&
        !world.hudMessageDisplayed() && !world.playerFlag383() && world.hudWeaponVisible())
        world.showWeaponTutorial();

    if (world.introAnimation() != -1 && !world.introAnimationOver()) world.updateIntroAnimation(elapsed);
    world.updateRevive(elapsed);
}

void RetailScriptManager::pause(RetailScriptManagerHost& world)
{
    paused = true;
    if (unknown104) {
        unknown104 = 0;
        world.hideAchievement();
    }
}

void RetailScriptManager::playerDrives(RetailScriptManagerHost& world, std::optional<int32_t> vehicleIndex,
                                       bool inCinematic)
{
    if (!vehicleIndex || inCinematic) {
        world.setVehicleNameAnimation(-1);
        nameTimer = 0;
        world.setText(0, -1);
    } else if (*vehicleIndex != -1) {
        world.setVehicleNameAnimation(25);
        nameTimer = 3000;
    }
}

RetailMissionConditionResult RetailBeQuick::evaluate(int32_t elapsedMs, bool cinematic)
{
    if (remaining <= 0) return {false, std::nullopt};
    if (cinematic) return {true, std::nullopt};
    const auto visible = remaining;
    // MissionConditionBeQuick::evaluate 0x336b86 `subs r3, r3, r2`: the elapsed time as is, no clamp
    // (int32 wrap). OG-265 review: was max(0, elapsed).
    remaining = static_cast<int32_t>(static_cast<uint32_t>(remaining) - static_cast<uint32_t>(elapsedMs));
    // OG-321: 0x336b6e sprintf(sp+0x14, "%02d:%02d:%d") of +4 before the subtraction (> 0 here), then
    // setText(15) and the +4 store above; the guard check 0x336b8e..0x336b94 -> __stack_chk_fail 0x336bd6
    // for a text of 8 characters or more.
    formatRetailMissionTimer(visible);
    return {true, visible};
}

// MissionConditionSetUsUpTheBomb ctor 0x337bc9: MissionConditionBeQuick(duration) 0x336a75, +8 = vehicle.
RetailSetUsUpTheBomb::RetailSetUsUpTheBomb(int32_t durationMs, Explode explode)
    : quick(durationMs), explodeVehicle(std::move(explode))
{
    if (!explodeVehicle)
        throw std::invalid_argument("unbound host: Vehicle::explode 0x003130a1 (MissionConditionSetUsUpTheBomb(int, "
                                    "Vehicle*) 0x00337bc9 needs its Vehicle)");
}

// MissionConditionSetUsUpTheBomb::evaluate 0x337b65.
RetailMissionConditionResult RetailSetUsUpTheBomb::evaluate(int32_t elapsedMs, bool cinematic)
{
    // MissionConditionBeQuick::evaluate 0x336af9 (`bl` 0x337b68): its timer-text abort (OG-321) ends the
    // evaluate before Vehicle::explode (it is reached only while the timer is shown, a passing evaluate).
    auto state = quick.evaluate(elapsedMs, cinematic);
    if (state.passes) return state;
    explodeVehicle(); // ldr r0, [r4, #8]; bl Vehicle::explode 0x3130a1
    return state;     // false
}

RetailMissionConditionResult RetailPhotographQuickly::evaluate(int32_t elapsedMs, bool targetPhotographed)
{
    if (!photographed && targetPhotographed) {
        photographed = true;
        remaining = 0;
        return {true, std::nullopt, true};
    }
    // MissionConditionPhotographQuickly::evaluate 0x3373fa `ble`: signed duration <= 0.
    if (remaining <= 0) return {photographed, std::nullopt};
    const auto visible = remaining;
    // 0x337454 `subs r3, r3, r2`: the elapsed time as is, no clamp (int32 wrap). OG-304: was max(0, elapsed).
    remaining = static_cast<int32_t>(static_cast<uint32_t>(remaining) - static_cast<uint32_t>(elapsedMs));
    // OG-321: 0x33743c sprintf(sp+0x14) of +4 before the subtraction (> 0 here), setText(15), the +4 store
    // above; the guard check 0x33745c..0x337462 -> __stack_chk_fail 0x33749e for 8 characters or more.
    formatRetailMissionTimer(visible);
    return {true, visible};
}

bool retailProtectionPasses(RetailProtectionTarget kind, bool dead, bool exploded)
{
    return !dead || (kind == RetailProtectionTarget::vehicle && !exploded);
}

std::string formatRetailMissionTimer(int32_t durationMs)
{
    if (durationMs < 0)
        throw std::logic_error("formatRetailMissionTimer(" + std::to_string(durationMs) +
                               "): MissionConditionBeQuick::evaluate 0x00336af9, MissionConditionPhotographQuickly::"
                               "evaluate 0x003373d1 and MissionConditionStayWithin::evaluate 0x0033820d format only "
                               "a timer >= 0.");
    if (durationMs >= retailMissionTimerTextLimitMs)
        throw std::runtime_error(
            "formatRetailMissionTimer(" + std::to_string(durationMs) +
            "): the original sprintf(\"%02d:%02d:%d\") into char[8] (MissionConditionBeQuick::evaluate 0x00336af9 / "
            "MissionConditionPhotographQuickly::evaluate 0x003373d1 sp+0x14, MissionConditionStayWithin::evaluate "
            "0x0033820d sp+0x3c) overwrites the stack guard and aborts in __stack_chk_fail 0x001c42e0.");
    char text[8];
    std::snprintf(text, sizeof text, "%02d:%02d:%d", durationMs / 60000, (durationMs / 1000) % 60,
                  (durationMs % 1000) / 100);
    return text;
}

std::array<float, 3> retailStayWithinPlayerPosition(RetailMissionPlayer& player)
{
    // 0x338232 GetPlayer; 0x338236 ldr +0xf0; 0x33823c `lsls r1, r3, #0x15; bpl 0x338288` (bit 10).
    if ((player.playerFlags240() & 0x400u) != 0 && player.playerHasVehicle()) // 0x338240..0x33824c (+4) vt+0xbc
        return player.playerVehiclePosition(); // 0x33824e GetPlayer, vt+0x1c getVehicle, vt+0x30 GetPosition
    return player.playerPosition();            // 0x338288 GetPlayer, (+4) vt+0x30 GetPosition
}

std::array<float, 3> retailStayBetweenPlayerPosition(RetailMissionPlayer& player)
{
    // 0x337dda GetPlayer; 0x337de6..0x337df0 vt+0x1c getVehicle, NULL: the Player (+4); 0x337df2..0x337dfa getVehicle
    // again; 0x337dfc vt+0x30 GetPosition of the one chosen.
    return player.playerHasVehicle() ? player.playerVehiclePosition() : player.playerPosition();
}

RetailScriptTransformations loadRetailScriptTransformations(const CityAssets& city)
{
    RetailScriptTransformations found;
    std::set<std::string, std::less<>> names; // the first record of a name, whatever its type, owns the name
    for (const auto& district : city.districts) {
        CityDataStream stream(district.objectsPath, district.objects); // GameObjectManager::Load 0x315d41's framing
        const auto count = stream.readInt();
        for (int32_t i = 0; i < count; ++i) {
            const auto size = stream.readInt();
            const auto end = static_cast<int64_t>(stream.tell()) + size;
            if (const auto tag = stream.peek4(); tag != 9) { // a SpawnPoint returns NULL, never linked
                const auto basic = stream.readGameObjectBasic();
                const bool first = names.insert(basic.name).second;
                if (first && (tag == 6 || tag == 10 || tag == 13)) {
                    CityCinematicPlacement target{};
                    target.actor = basic.name;
                    target.position = basic.position;
                    target.rotationDegrees = basic.rotation;
                    target.visible = true;
                    target.playerTeleport = true;
                    const auto unknown72 = stream.readInt(); // Structs::Marker +72 / +76
                    const auto unknown76 = stream.readInt();
                    const auto ids = cityTransformationTriangle(unknown72, unknown76);
                    target.targetMaterial = ids[0];
                    target.targetTriangle = ids[1];
                    found.emplace(basic.name, std::move(target));
                }
            }
            stream.seek(end);
        }
    }
    return found;
}

RetailStayWithin::RetailStayWithin(int32_t distanceCm, int32_t warningTextId)
    // ctor 0x3381e8: __aeabi_idiv(distance, 100), `muls r3, r0, r3` (int32 wrap) -> +8
    : radiusSquared(static_cast<int32_t>(static_cast<uint32_t>(distanceCm / 100) *
                                         static_cast<uint32_t>(distanceCm / 100))),
      textId(warningTextId)
{
}

bool RetailStayWithin::evaluate(const std::array<float, 3>& position, const std::array<float, 3>& target,
                                 int32_t elapsedMs)
{
    // evaluate 0x33820d: fsub (player - target) x/y/z, fmul/fadd (x*x + y*y) + z*z, fdiv 10000.f (0x461c4000),
    // __aeabi_f2iz, then the signed `ble` against +8 at 0x3382fc.
    const float x = position[0] - target[0], y = position[1] - target[1], z = position[2] - target[2];
    outside = retailF2iz((x * x + y * y + z * z) / 10000.f) > radiusSquared;
    if (!outside) {
        // 0x33839a: +0xc = +0x10; then +0xc == +0x10 -> setText(15, NULL) (0x3383c6); return +0xc > 0.
        timer = graceMs;
        timerShown = false;
        return timer > 0;
    }
    // 0x338300 `subs r7, r3, r7`: the elapsed time as is, no clamp (int32 wrap). OG-310: was max(0, elapsed).
    timer = static_cast<int32_t>(static_cast<uint32_t>(timer) - static_cast<uint32_t>(elapsedMs));
    if (timer == graceMs) {
        // 0x33831a beq: setText(15, NULL), return +0xc > 0 (the timer is not clamped or shown).
        timerShown = false;
        return true;
    }
    if (timer < 0) timer = 0; // 0x33831e blt -> 0x3383d6: +0xc = 0
    // 0x338360 sprintf(sp+0x3c) of +0xc, setText(15, text): >= 6000000 aborts in __stack_chk_fail.
    formatRetailMissionTimer(timer);
    timerShown = true;
    return timer > 0;
}

std::optional<int32_t> RetailStayWithin::warningText() const
{
    return outside ? std::optional{textId} : std::nullopt;
}

std::optional<int32_t> RetailStayWithin::timerText() const
{
    return timerShown ? std::optional{timer} : std::nullopt;
}

std::optional<float> RetailStayBetween::gauge(const std::array<float, 3>& position,
                                              const std::array<float, 3>& target) const
{
    if (targetRemoved) return std::nullopt;
    // evaluate 0x337db8: three fsub (player - target), fmul/fadd in single precision, f2d, sqrt, d2f;
    // fcmpgt maximum, fcmplt minimum; (d - min) / (max - min) by fsub, fsub, fdiv.
    const float dx = position[0] - target[0];
    const float dy = position[1] - target[1];
    const float dz = position[2] - target[2];
    const float xx = dx * dx;
    const float yy = dy * dy;
    const float xy = xx + yy;
    const float zz = dz * dz;
    const float squared = xy + zz;
    const float distance = static_cast<float>(std::sqrt(static_cast<double>(squared)));
    const float maximum = static_cast<float>(maximumCm), minimum = static_cast<float>(minimumCm);
    if (distance > maximum || distance < minimum) return std::nullopt;
    const float offset = distance - minimum;
    const float range = maximum - minimum;
    return offset / range;
}

// ---- OG-166: MissionConditionDriveWell slot ----

// The RetailDriveWellHost of one MissionConditionDriveWell object (RetailDriveWellSlot in retail_mission.h
// lists each binding).
struct RetailDriveWellSlot::State final : RetailDriveWellHost {
    State(RetailDriveWellVehicle& vehicle, const RetailWantedState& wanted, RetailSpyGaugeHud& hud, Log log)
        : car(vehicle), wantedState(wanted), hudManager(hud), sink(std::move(log)) {}
    RetailDriveWellVehicle& car;
    const RetailWantedState& wantedState;
    RetailSpyGaugeHud& hudManager; // Application::GetInstance()->GetHudManager()
    Log sink;
    std::optional<RetailMissionConditionDriveWell> condition;
    bool deleted = false;

    int32_t vehicleHealth() override { return car.health(); }
    uint8_t vehicleFlags511() override { return car.flags511(); }
    void setVehicleFlags511(uint8_t value) override { car.setFlags511(value); }
    float vehicleSpeed() override { return car.speedKmh(); }
    std::array<bool, 4> wheelContacts() override { return car.wheelContacts(); }
    float skidAmount() override { return car.skid(); }
    int32_t wantedLevel() override { return wantedState.level(); }
    void showSpyGauge(bool show) override { hudManager.showSpyGauge(show); }
    void useDriveWellBackground() override { hudManager.useDriveWellBGInSpyGauge(); }
    void useSpyBackground() override { hudManager.useSpyBGInSpyGauge(); }
    void setSpyGauge(float percentage) override { hudManager.setSpyGaugePercentage(percentage); }
    void log(int32_t kind, double value) override
    {
        if (kind < 0 || kind >= 7) throw std::logic_error("MissionConditionDriveWell log kind out of range.");
        if (sink) return sink(kind, value);
        std::printf(retailDriveWellLog[kind], value);
    }
};

RetailDriveWellSlot::RetailDriveWellSlot(RetailDriveWellVehicle& vehicle, const RetailWantedState& wanted,
                                         RetailSpyGaugeHud& hud, Log log)
    : state(std::make_shared<State>(vehicle, wanted, hud, std::move(log)))
{
    state->condition.emplace(*state);
}

bool RetailDriveWellSlot::evaluate(int32_t elapsedMs)
{
    if (state->deleted) throw std::logic_error("MissionConditionDriveWell::evaluate after its destructor.");
    return state->condition->evaluate(*state, elapsedMs);
}

void RetailDriveWellSlot::destroy()
{
    if (state->deleted) return;
    state->condition->destroy(*state);
    state->deleted = true;
}

bool RetailDriveWellSlot::destroyed() const { return state->deleted; }
RetailDriveWellSlot::Hud RetailDriveWellSlot::hud() const
{
    const auto& gauge = state->hudManager.spyGaugeComponent();
    return {gauge.isVisible(), gauge.fillFrame == gauge.driveWellFrame, gauge.fillRight};
}
RetailMissionConditionDriveWell::Fields RetailDriveWellSlot::fields() const { return state->condition->fields(); }
const RetailDriveWellVehicle& RetailDriveWellSlot::vehicle() const { return state->car; }

void RetailMissionConditions::clear()
{
    for (size_t slot = 0; slot < conditions.size(); ++slot) destroy(slot);
    conditions.clear();
}

void RetailMissionConditions::destroy(size_t slot)
{
    auto& destroyed = entry(slot);
    if (destroyed.deleted) return;
    destroyed.deleted = true;
    if (auto* drive = std::get_if<RetailDriveWellSlot>(&destroyed.condition)) drive->destroy();
    // OG-242: ~MissionConditionStayBetween 0x338110: CHudManager::showSpyGauge(false) 0x323841, then (OG-694)
    // EventManager::detach 0x35488c (0x33813e).
    if (std::holds_alternative<RetailStayBetween>(destroyed.condition)) {
        boundSpyGauge("CHudManager::showSpyGauge 0x00323841 (~MissionConditionStayBetween 0x00338111)")
            .showSpyGauge(false);
        if (destroyed.receiver) {
            if (!stayBetweenEvents)
                throw std::logic_error("~MissionConditionStayBetween 0x00338111: its EventManager is no longer bound "
                                       "(RetailMissionConditions::bindStayBetweenEvents).");
            stayBetweenEvents->detach(std::move(destroyed.receiver));
        }
    }
    // OG-264: ~MissionConditionProtectCar 0x3378dc: CHudManager::useSpyBGInSpyGauge 0x323811.
    if (const auto* kind = std::get_if<RetailProtectionTarget>(&destroyed.condition);
        kind && *kind == RetailProtectionTarget::vehicle)
        boundSpyGauge("CHudManager::useSpyBGInSpyGauge 0x00323811 (~MissionConditionProtectCar 0x003378dd)")
            .useSpyBGInSpyGauge();
    // OG-753: the marks of the target (~MissionConditionStayWithin 0x3385f4 / 0x3385fe, ~MissionConditionStayBetween
    // 0x338148), then the texts: slot 15 of BeQuick (also SetUsUpTheBomb), PhotographQuickly and StayWithin, slot 16 of
    // StayWithin.
    if (destroyed.destructor) destroyed.destructor();
    if (!conditionWorld) return;
    const bool stayWithin = std::holds_alternative<RetailStayWithin>(destroyed.condition);
    if (stayWithin || std::holds_alternative<RetailBeQuick>(destroyed.condition) ||
        std::holds_alternative<RetailSetUsUpTheBomb>(destroyed.condition) ||
        std::holds_alternative<RetailPhotographQuickly>(destroyed.condition))
        conditionWorld->setMenuText(retailMissionTimerSlot, nullptr);
    if (stayWithin) conditionWorld->setMenuText(retailStayWithinSlot, nullptr);
}

// OG-753: the MenuManager and Player calls of the evaluates, from what evaluateEntry found.
void RetailMissionConditions::present(const Entry& shownEntry, bool passes, const RetailMissionConditionUpdate& shown)
{
    auto& world = *conditionWorld;
    const auto showTimer = [&] {
        const auto text = formatRetailMissionTimer(*shown.timerMs);
        world.setMenuText(retailMissionTimerSlot, &text);
    };
    if (std::holds_alternative<RetailBeQuick>(shownEntry.condition) ||
        std::holds_alternative<RetailSetUsUpTheBomb>(shownEntry.condition)) {
        // BeQuick 0x336af9: the running timer; in a cinematic only a text that is shown is taken away; at the end always.
        if (shown.timerMs) showTimer();
        else if (!passes || world.menuText(retailMissionTimerSlot)) world.setMenuText(retailMissionTimerSlot, nullptr);
    } else if (std::holds_alternative<RetailPhotographQuickly>(shownEntry.condition)) {
        // PhotographQuickly 0x3373d1: the photograph clears the photo targets (0x337486) and the text, once. A timer that
        // ran out changes no text; the destructor takes it away.
        if (shown.clearPhotoTargets) {
            world.clearPhotoTargets();
            world.setMenuText(retailMissionTimerSlot, nullptr);
        }
        if (shown.timerMs) showTimer();
    } else if (std::holds_alternative<RetailStayWithin>(shownEntry.condition)) {
        // StayWithin 0x33820d: slot 16 only when it changes, slot 15 always.
        if (shown.warningText.has_value() != world.menuText(retailStayWithinSlot)) {
            if (shown.warningText) {
                const auto text = world.gameString(*shown.warningText);
                world.setMenuText(retailStayWithinSlot, &text);
            } else {
                world.setMenuText(retailStayWithinSlot, nullptr);
            }
        }
        if (shown.timerMs) showTimer();
        else world.setMenuText(retailMissionTimerSlot, nullptr);
    }
}

RetailSpyGaugeHud& RetailMissionConditions::boundSpyGauge(const char* callee) const
{
    if (!spyGauge) unbound((std::string(callee) + " (RetailMissionConditions::bindSpyGauge)").c_str());
    return *spyGauge;
}

const RetailDriveWellSlot* RetailMissionConditions::driveWell(size_t slot) const
{
    return std::get_if<RetailDriveWellSlot>(&const_cast<RetailMissionConditions*>(this)->entry(slot).condition);
}

bool RetailMissionConditions::add(RetailMissionCondition condition, std::string target, int32_t failureCause,
                                  std::function<void()> destructor)
{
    constexpr size_t capacity = 8;
    // OG-265: BeQuick has no target; DriveWell (ctor 0x337151) and SetUsUpTheBomb (ctor 0x337bc9) keep
    // their Vehicle* and never look it up by name.
    const bool byIdentity = std::holds_alternative<RetailBeQuick>(condition) ||
                            std::holds_alternative<RetailDriveWellSlot>(condition) ||
                            std::holds_alternative<RetailSetUsUpTheBomb>(condition);
    if (!byIdentity && target.empty())
        throw std::invalid_argument("Retail mission condition requires a target.");
    // OG-242: MissionConditionStayBetween ctor 0x337eb4: useSpyBGInSpyGauge, then showSpyGauge(true).
    if (std::holds_alternative<RetailStayBetween>(condition)) {
        auto& hud = boundSpyGauge("CHudManager +152 SpyGauge (MissionConditionStayBetween ctor 0x00337eb5)");
        hud.useSpyBGInSpyGauge();
        hud.showSpyGauge(true);
    }
    // OG-264: MissionConditionProtectCar ctor 0x337718: useDriveBadBGInSpyGauge 0x323821.
    if (const auto* kind = std::get_if<RetailProtectionTarget>(&condition); kind && *kind == RetailProtectionTarget::vehicle)
        boundSpyGauge("CHudManager::useDriveBadBGInSpyGauge 0x00323821 (MissionConditionProtectCar ctor 0x00337719)")
            .useDriveBadBGInSpyGauge();
    if (conditions.size() == capacity) return false;
    // OG-694: the ctor's EventManager::attach 0x354860 (0x337f06), after its spy gauge calls.
    std::shared_ptr<bool> attacked;
    std::shared_ptr<void> receiver;
    if (stayBetweenEvents && std::holds_alternative<RetailStayBetween>(condition)) {
        attacked = std::make_shared<bool>(false);
        receiver = stayBetweenEvents->attach(target, attacked);
    }
    conditions.push_back({std::move(condition), std::move(target), failureCause, false, std::move(attacked),
                          std::move(receiver), std::move(destructor)});
    return true;
}

bool RetailMissionConditions::add(const CityMissionConditionCommand& command)
{
    using Type = CityMissionConditionType;
    switch (command.type) {
    case Type::protectNpc: return add(RetailProtectionTarget::character, command.target, command.argument);
    case Type::protectCar: return add(RetailProtectionTarget::vehicle, command.target, command.argument);
    case Type::stayWithin: return add(RetailStayWithin(command.argument, command.warningText), command.target);
    case Type::stayBetween: return add(RetailStayBetween{command.argument, command.minimumDistanceCm}, command.target);
    case Type::beQuick: return add(RetailBeQuick(command.argument));
    case Type::photographQuickly: return add(RetailPhotographQuickly(command.argument), command.target);
    }
    throw std::invalid_argument("Unsupported retail mission condition command.");
}

bool RetailMissionConditions::apply(const CityScriptCommand& command)
{
    if (command.opcode == 68) {
        if (!command.payload.empty()) throw std::runtime_error("Invalid MissionClearConditions payload.");
        clear();
        return true;
    }
    const auto condition = decodeCityMissionCondition(command);
    if (!condition) return false;
    add(*condition);
    return true;
}

void RetailMissionConditions::targetRemoved(std::string_view name)
{
    for (auto& entry : conditions) {
        if (auto* distance = std::get_if<RetailStayBetween>(&entry.condition); distance && entry.target == name)
            distance->targetRemoved = true;
    }
}

namespace {
// The target's GetPosition (vt+0x30). A target it cannot be read from (the original dereferences NULL) is named.
std::array<float, 3> targetPosition(const RetailMissionTargetState& target, const std::string& name, const char* caller)
{
    if (!target.getPosition) return target.position;
    try {
        return target.getPosition();
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(caller) + ", condition target " + name + ": " + error.what());
    }
}
}

bool RetailMissionConditions::evaluateEntry(Entry& entry, int32_t elapsedMs, bool cinematic,
                                            const std::array<float, 3>& playerPosition,
                                            const RetailMissionTargetLookup& findTarget,
                                            RetailMissionConditionUpdate& result, bool speculative) const
{
    // OG-166: DriveWell reads its own Vehicle and WantedLevelManager, not the frame's targets.
    if (auto* drive = std::get_if<RetailDriveWellSlot>(&entry.condition)) {
        if (speculative)
            throw std::logic_error("RetailMissionConditions::wouldFail: MissionConditionDriveWell::evaluate 0x336e11 "
                                   "changes its one condition object and the spy gauge; it has no speculative evaluate.");
        return drive->evaluate(elapsedMs);
    }
    if (auto* timer = std::get_if<RetailBeQuick>(&entry.condition)) {
        const auto state = timer->evaluate(elapsedMs, cinematic);
        result.timerMs = state.timerMs;
        return state.passes;
    }
    // OG-265: SetUsUpTheBomb reads its own timer and Vehicle, not the frame's targets. wouldFail tests the
    // BeQuick timer of its copy only: no Vehicle::explode.
    if (auto* bomb = std::get_if<RetailSetUsUpTheBomb>(&entry.condition)) {
        const auto state =
            speculative ? bomb->beQuick().evaluate(elapsedMs, cinematic) : bomb->evaluate(elapsedMs, cinematic);
        result.timerMs = state.timerMs;
        return state.passes;
    }
    if (const auto* distance = std::get_if<RetailStayBetween>(&entry.condition)) {
        const auto target = findTarget(entry.target);
        if (!target || target->dead) return false;
        // 0x337dce, the +0x14 byte: before either GetPosition
        if (distance->targetRemoved || (entry.attacked && *entry.attacked)) return false;
        // OG-646: evaluate 0x337dda..0x337e04 reads the Player (or his Vehicle) position itself.
        const auto value = distance->gauge(
            missionPlayer ? retailStayBetweenPlayerPosition(*missionPlayer) : playerPosition,
            targetPosition(*target, entry.target, "MissionConditionStayBetween::evaluate 0x337e0e"));
        if (!value) return false;
        if (speculative) return true; // wouldFail: evaluate 0x337db8's tests without its Gauge::setPercentage
        // the +152 (0x98) load and Gauge::setPercentage 0x327f91 (the bl at 0x337ea8)
        boundSpyGauge("CHudManager +152 Gauge::setPercentage 0x00327f91 (MissionConditionStayBetween::evaluate "
                      "0x00337db9)")
            .setSpyGaugePercentage(*value);
        return true;
    }
    const auto target = findTarget(entry.target);
    if (!target) throw std::runtime_error("Missing retail mission condition target " + entry.target);
    if (auto* photo = std::get_if<RetailPhotographQuickly>(&entry.condition)) {
        const auto state = photo->evaluate(elapsedMs, target->photographed);
        result.timerMs = state.timerMs;
        result.clearPhotoTargets |= state.clearPhotoTargets;
        return state.passes;
    }
    if (auto* distance = std::get_if<RetailStayWithin>(&entry.condition)) {
        // OG-321: evaluate 0x338232..0x338294 reads the Player (or its Vehicle) position itself.
        const auto position = missionPlayer ? retailStayWithinPlayerPosition(*missionPlayer) : playerPosition;
        const bool passes = distance->evaluate(
            position, targetPosition(*target, entry.target, "MissionConditionStayWithin::evaluate 0x33820d"), elapsedMs);
        result.warningText = distance->warningText();
        result.timerMs = distance->timerText();
        return passes;
    }
    const auto kind = std::get<RetailProtectionTarget>(entry.condition);
    return retailProtectionPasses(kind, target->dead, target->exploded);
}

RetailMissionConditions::Entry& RetailMissionConditions::entry(size_t slot)
{
    if (slot >= conditions.size())
        throw std::out_of_range("Mission condition slot " + std::to_string(slot) + " is not registered.");
    return conditions[slot];
}

bool RetailMissionConditions::evaluate(size_t slot, int32_t elapsedMs, bool cinematic,
                                       const std::array<float, 3>& playerPosition,
                                       const RetailMissionTargetLookup& findTarget,
                                       RetailMissionConditionUpdate& presentation)
{
    auto& evaluated = entry(slot);
    const bool passes = evaluateEntry(evaluated, elapsedMs, cinematic, playerPosition, findTarget, presentation);
    if (conditionWorld) present(evaluated, passes, presentation);
    return passes;
}

int32_t RetailMissionConditions::cause(size_t slot) const
{
    return const_cast<RetailMissionConditions*>(this)->entry(slot).failureCause;
}

bool RetailMissionConditions::isStayWithin(size_t slot) const
{
    return std::holds_alternative<RetailStayWithin>(const_cast<RetailMissionConditions*>(this)->entry(slot).condition);
}

size_t RetailMissionConditionSlots::checked(int32_t slot) const
{
    if (slot < 0 || static_cast<size_t>(slot) >= list.size())
        throw std::out_of_range("Mission condition slot " + std::to_string(slot) + " has no registered condition.");
    return static_cast<size_t>(slot);
}

bool RetailMissionConditionSlots::evaluate(int32_t slot, int32_t elapsedMs)
{
    const auto index = checked(slot);
    if (last.size() < list.size()) last.resize(list.size());
    last[index] = {};
    if (!frame.findTarget) throw std::logic_error("RetailMissionConditionSlots::evaluate before setFrame.");
    const auto& position =
        frame.stayWithinPosition && list.isStayWithin(index) ? *frame.stayWithinPosition : frame.playerPosition;
    return list.evaluate(index, elapsedMs, frame.cinematic, position, frame.findTarget, last[index]);
}

int32_t RetailMissionConditionSlots::cause(int32_t slot) const
{
    return list.cause(checked(slot));
}

void RetailMissionConditionSlots::draw(int32_t slot)
{
    const auto index = checked(slot);
    if (index >= last.size()) return; // not evaluated yet: the condition has nothing to present
    const auto& shown = last[index];
    if (shown.timerMs) presented.timerMs = shown.timerMs;
    if (shown.warningText) presented.warningText = shown.warningText;
    presented.clearPhotoTargets |= shown.clearPhotoTargets;
}

void RetailMissionConditionSlots::remove(int32_t slot)
{
    const auto index = checked(slot);
    if (index != deleted)
        throw std::logic_error("Mission::clearConditions deletes its slots in order; slot " + std::to_string(slot) +
                               " was deleted out of order.");
    list.destroy(index); // OG-166: the delete runs the condition's destructor at once
    if (++deleted == list.size()) {
        list.clear();
        last.clear();
        deleted = 0;
    }
}

RetailMissionConditionUpdate RetailMissionConditions::update(
    int32_t elapsedMs, bool cinematic, const std::array<float, 3>& playerPosition,
    const RetailMissionTargetLookup& findTarget)
{
    RetailMissionConditionUpdate result;
    for (auto& entry : conditions) {
        const bool passes = evaluateEntry(entry, elapsedMs, cinematic, playerPosition, findTarget, result);
        if (!passes) {
            result.failureCause = entry.failureCause;
            result.timerMs.reset();
            result.warningText.reset();
            clear();
            break;
        }
    }
    return result;
}

std::optional<int32_t> RetailMissionConditions::wouldFail(bool cinematic, const std::array<float, 3>& playerPosition,
                                                          const RetailMissionTargetLookup& findTarget) const
{
    // update()'s per-condition test (evaluateEntry, speculative) on a copy of each condition, with no
    // elapsed time; the copies and their presentation are dropped. A DriveWell copy would share its one
    // condition object, so evaluateEntry throws before evaluating it.
    for (const auto& entry : conditions) {
        Entry copy = entry;
        RetailMissionConditionUpdate ignored;
        if (!evaluateEntry(copy, 0, cinematic, playerPosition, findTarget, ignored, true)) return entry.failureCause;
    }
    return std::nullopt;
}

void bindRetailCheckpointMarker(RetailTravelHooks& travel, std::string_view checkpoint, std::optional<double>& marker,
                                std::function<double()> clock, const char* missing)
{
    travel.setActive = [&marker, checkpoint, clock = std::move(clock), missing](std::string_view name, bool active) {
        if (name != checkpoint) {
            if (missing) throw std::logic_error(missing);
            return;
        }
        if (active) marker = clock();
        else marker.reset();
    };
    travel.checkpointEnabled = [&marker, checkpoint](std::string_view name) -> std::optional<bool> {
        if (name != checkpoint) return std::nullopt;
        return marker.has_value();
    };
}

void RetailShopLock::scriptCommand(uint32_t script, int32_t opcode)
{
    switch (opcode) {
    case 76: // LockShop 0x33a6d2
        lock();                        // Shop::lock 0x33a6dc
        scriptActions[script] |= 8;    // setScriptObjectAction(8) 0x33a6e6
        return;
    case 77: // UnlockShop 0x33a6b4
        unlock();                      // Shop::unlock 0x33a6be
        scriptActions[script] |= 16;   // setScriptObjectAction(16) 0x33a6c8
        return;
    case 64:  // WaitCheckpoint
    case 105: // WaitCheckpointCar: the same body (0x33a8fe), a Shop source (s_type 13, 0x33a9bc)
        unlock();                      // Shop::unlock 0x33b7ec
        scriptActions[script] |= 16;   // setScriptObjectAction(16) 0x33b7f6
        return;
    default:
        throw std::logic_error("RetailShopLock: opcode " + std::to_string(opcode) +
                               " records no shop action (only LockShop 76, UnlockShop 77 and WaitCheckpoint 64 / 105 do).");
    }
}

void RetailShopLock::rewind(uint32_t script, bool ended)
{
    const auto entry = scriptActions.find(script);
    if (entry == scriptActions.end()) return; // no map entry for the shop: the walk never reaches it
    if (!ended) { // Script::isEnded 0x339a06: an ended script skips the walk (beq 0x339a0c)
        if (entry->second & 8) unlock();       // 0x339a80, Shop::unlock 0x339b24
        else if (entry->second & 16) lock();   // 0x339a84, Shop::lock 0x339bca
    }
    scriptActions.erase(entry); // clearScriptObjectAction 0x339a10
}

int32_t RetailShopLock::actions(uint32_t script) const
{
    const auto entry = scriptActions.find(script);
    return entry == scriptActions.end() ? 0 : entry->second;
}
