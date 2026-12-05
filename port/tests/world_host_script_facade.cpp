// OG-270 / OG-292 / OG-298 (HOST_INVENTORY.md cluster K33): the production RetailScriptHost facade
// (world_host_script_facade.h).
//
// Table-driven routing: the facade template over six recording parts (one per K33..K38 part, each with exactly
// the methods the real part has, same names and signatures). Every RetailScriptHost part row is called once with
// distinct arguments; the row must reach its one part exactly once with the same arguments, and the facade must
// return that part's result unchanged; the K37 rows before bindFlow are a composition error.
// World rows (OG-292, OG-298): the 33 rows no part owns. Over owners that throw if touched, each world row stops
// at its first native owner (or the NULL handle), none reaching a part. Over a rig of native owners (the shared K33
// rig, tests/world_host_script_rig.h:
// a GameObjectManager of native objects, the canonical RetailPlayerObject, native NPCs / Checkpoints /
// SceneCameras, RetailAudio, RetailWantedLevelManager, RetailMission, RetailCameraManager) each world row reaches
// its owner, compared against the original ARM bodies run under unicorn
// (port/build/reviews/OG-298/work/og298_oracle.py, extending OG-292's og292_oracle.py ->
// world_host_script_facade_original.inc). OG-298: speed (LevelObject vt+0x58 GetSpeed per class) and
// vehicleTagForKill (Vehicle::tagForKill 0x30a8f5).
// Production: RetailWorldScriptHost over the real K33 / K34 / K35 / K36 / K38 parts (owners that throw if
// touched): a NULL-handle row of each reaches that part's own NULL-dereference stop. The parts' behaviour is
// their own tests' (tests/world_host_script_*.cpp).
//
// The part row lists below are generated from the RetailScriptHost declaration (retail_script_vm.h) and the part
// classes by port/build/reviews/OG-270/work/gen.py (rows).
#include "world_host_script_facade.h"
#include "world_host_script_rig.h"

#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_collada_animator.h"
#include "retail_height.h"
#include "retail_level_object_kinds.h"
#include "retail_lock.h"
#include "retail_minimap.h"
#include "retail_mission_lifecycle.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "retail_wanted_test_host.h"
#include "retail_world_resources.h"
#include "retail_weapon_manager.h"
#include "world_host_script_game.h"
#include "world_host_spawn.h"
#include "world_host_wanted.h"
#include "world_session_strict_hosts.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
int checks = 0;
void require(bool value, const std::string &what) {
    if (!value)
        throw std::runtime_error("FAILED: " + what);
    ++checks;
}
template <class F> std::string thrownLogic(F f) {
    try {
        f();
    } catch (const std::logic_error &error) {
        return error.what();
    }
    return {};
}
bool contains(const std::string &text, const std::string &needle) { return text.find(needle) != std::string::npos; }

// ---------------------------------------------------------------- argument / result formatting
template <class T> std::string str(const T &value) {
    if constexpr (std::is_same_v<T, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_floating_point_v<T>) {
        std::ostringstream out;
        out << value;
        return out.str();
    } else if constexpr (std::is_integral_v<T>) {
        return std::to_string(static_cast<long long>(value)) + "/" + std::to_string(sizeof(T));
    } else {
        static_assert(std::is_integral_v<T>, "no formatter");
        return {};
    }
}
std::string str(const std::string &value) { return '"' + value + '"'; }
std::string str(const RetailScriptVec3 &v) { return "(" + str(v.x) + " " + str(v.y) + " " + str(v.z) + ")"; }
std::string str(const RetailScriptQuaternion &q) {
    return "(" + str(q.x) + " " + str(q.y) + " " + str(q.z) + " " + str(q.w) + ")";
}
std::string str(const RetailScriptCondition &c) {
    return "condition(" + std::to_string(static_cast<int>(c.kind)) + " " + str(c.target) + " " + str(c.first) + " " +
           str(c.second) + " " + str(c.maximum) + " " + str(c.minimum) + ")";
}
std::string str(std::int32_t *pointer) {
    std::ostringstream out;
    out << static_cast<const void *>(pointer);
    return out.str();
}
std::string str(const std::optional<std::string> &value) { return value ? str(*value) : "nullopt"; }
std::string str(const std::vector<RetailScriptObject> &values) {
    std::string out = "[";
    for (auto v : values)
        out += str(v) + " ";
    return out + "]";
}
std::string str(const std::array<bool, 4> &values) {
    std::string out = "[";
    for (auto v : values)
        out += str(v) + " ";
    return out + "]";
}
template <class Tuple> std::string line(const char *part, const char *name, const Tuple &args) {
    std::string out = std::string(part) + " " + name + "(";
    std::apply([&](const auto &...a) { ((out += str(a) + ","), ...); }, args);
    return out + ")";
}

// The value a recording part returns for each result type (distinct from the type's default).
template <class R> R canned() {
    if constexpr (std::is_void_v<R>) {
        return;
    } else if constexpr (std::is_same_v<R, bool>) {
        return true;
    } else if constexpr (std::is_same_v<R, float>) {
        return 2.75f;
    } else if constexpr (std::is_same_v<R, RetailScriptObject>) {
        return 0xabc0;
    } else if constexpr (std::is_integral_v<R>) {
        return static_cast<R>(0x5a);
    } else if constexpr (std::is_same_v<R, RetailScriptVec3>) {
        return {7.5f, -8.5f, 9.5f};
    } else if constexpr (std::is_same_v<R, RetailScriptQuaternion>) {
        return {0.5f, -0.5f, 0.25f, 0.75f};
    } else if constexpr (std::is_same_v<R, std::optional<std::string>>) {
        return std::string("canned");
    } else if constexpr (std::is_same_v<R, std::vector<RetailScriptObject>>) {
        return {0x10, 0x20};
    } else if constexpr (std::is_same_v<R, std::array<bool, 4>>) {
        return {true, false, true, false};
    } else {
        static_assert(std::is_void_v<R>, "no canned value");
    }
}

std::vector<std::string> calls; // what the recording parts received, in order
template <class R, class Tuple> R record(const char *part, const char *name, const Tuple &args) {
    calls.push_back(line(part, name, args));
    return canned<R>();
}

// ---------------------------------------------------------------- the rows (gen.py rows)
#define K33_ROWS(X) \
    X(K33, gameObjects, (), (), ()) \
    X(K33, isEnabled, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, enable, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, disable, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, isDead, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, showHighlight, (RetailScriptObject object, std::int32_t id), (object, id), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K33, isPhotographed, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, metatype, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, stop, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, position, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, rotation, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, setPosition, (RetailScriptObject object, const RetailScriptVec3 &value), (object, value), \
      (RetailScriptObject{0x1000}, RetailScriptVec3{2.5f, 3.5f, 4.5f})) \
    X(K33, setRotation, (RetailScriptObject object, const RetailScriptQuaternion &value), (object, value), \
      (RetailScriptObject{0x1000}, RetailScriptQuaternion{0.1f, 0.2f, 0.3f, 0.9f})) \
    X(K33, front, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, materialId, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, triangleId, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, objectFlags, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K33, setObjectFlags, (RetailScriptObject object, std::uint32_t flags), (object, flags), \
      (RetailScriptObject{0x1000}, std::uint32_t(0x80000001u))) \
    X(K33, setAnimation, \
      (RetailScriptObject object, const std::string &name, std::int32_t speed, bool a, bool b, bool c), \
      (object, name, speed, a, b, c), \
      (RetailScriptObject{0x1000}, std::string("arg1"), std::int32_t(-102), false, true, false)) \
    X(K33, setNextAnimation, \
      (RetailScriptObject object, const std::string &name, std::int32_t speed, bool a, bool b, bool c), \
      (object, name, speed, a, b, c), \
      (RetailScriptObject{0x1000}, std::string("arg1"), std::int32_t(-102), false, true, false)) \
    X(K33, setNextAnimationIndex, \
      (RetailScriptObject object, std::int32_t id, std::int32_t speed, bool a, bool b, bool c), \
      (object, id, speed, a, b, c), \
      (RetailScriptObject{0x1000}, std::int32_t(-101), std::int32_t(-102), false, true, false)) \
    X(K33, setAnimationSpeedMultiplier, (RetailScriptObject object, std::int32_t speed), (object, speed), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K33, pathSize, (RetailScriptObject path), (path), (RetailScriptObject{0x1000})) \
    X(K33, shopLock, (RetailScriptObject shop), (shop), (RetailScriptObject{0x1000})) \
    X(K33, shopUnlock, (RetailScriptObject shop), (shop), (RetailScriptObject{0x1000})) \
    X(K33, shopTrigger, (RetailScriptObject shop, bool value), (shop, value), (RetailScriptObject{0x1000}, false)) \
    X(K33, shopTriggered, (RetailScriptObject shop), (shop), (RetailScriptObject{0x1000})) \
    X(K33, lockTarget, (), (), ()) \
    X(K33, placeItem, (std::int32_t item, const RetailScriptVec3 &p), (item, p), \
      (std::int32_t(-100), RetailScriptVec3{2.5f, 3.5f, 4.5f})) \
    X(K33, removeAllPlacedItems, (), (), ()) \
    X(K33, lrand48, (), (), ())

#define K34_ROWS(X) \
    X(K34, initPhysics, \
      (RetailScriptObject object, std::uint16_t material, std::uint16_t triangle, const RetailScriptVec3 &position), \
      (object, material, triangle, position), \
      (RetailScriptObject{0x1000}, std::uint16_t(501), std::uint16_t(502), RetailScriptVec3{4.5f, 5.5f, 6.5f})) \
    X(K34, vehicleFlags, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, setVehicleFlags, (RetailScriptObject vehicle, std::uint32_t flags), (vehicle, flags), \
      (RetailScriptObject{0x1000}, std::uint32_t(0x80000001u))) \
    X(K34, setVehicleAiTarget, (RetailScriptObject vehicle, RetailScriptObject target), (vehicle, target), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K34, vehicleCruiseSpeed, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, setVehicleTargetSpeed, (RetailScriptObject vehicle, float speed), (vehicle, speed), \
      (RetailScriptObject{0x1000}, 2.25f)) \
    X(K34, vehicleAiState, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleExploding, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleExplosionFinished, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleEventFlags, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, setVehicleEventFlags, (RetailScriptObject vehicle, std::uint8_t flags), (vehicle, flags), \
      (RetailScriptObject{0x1000}, std::uint8_t(0x81))) \
    X(K34, vehicleWheelContacts, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleSkid, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehiclePath, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleWaypoint, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleSetPath, (RetailScriptObject vehicle, RetailScriptObject path), (vehicle, path), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K34, vehicleLoopPath, (RetailScriptObject vehicle, bool loop), (vehicle, loop), \
      (RetailScriptObject{0x1000}, false)) \
    X(K34, vehicleSetSpeed, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleDriveTo, (RetailScriptObject vehicle, const RetailScriptVec3 &p, bool flag), (vehicle, p, flag), \
      (RetailScriptObject{0x1000}, RetailScriptVec3{2.5f, 3.5f, 4.5f}, true)) \
    X(K34, vehicleExplode, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleStartDriving, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000})) \
    X(K34, vehicleHealth, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000}))

#define K35_ROWS(X) \
    X(K35, vehicle, (RetailScriptObject character), (character), (RetailScriptObject{0x1000})) \
    X(K35, setTurnDirection, (RetailScriptObject character, const RetailScriptVec3 &d), (character, d), \
      (RetailScriptObject{0x1000}, RetailScriptVec3{2.5f, 3.5f, 4.5f})) \
    X(K35, startTurn, (RetailScriptObject character, float speed), (character, speed), \
      (RetailScriptObject{0x1000}, 2.25f)) \
    X(K35, initInVehicle, (RetailScriptObject character, RetailScriptObject vehicle), (character, vehicle), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K35, goToVehicle, (RetailScriptObject character, RetailScriptObject vehicle, bool a, bool b, bool c, bool d), \
      (character, vehicle, a, b, c, d), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001}, true, false, true, false)) \
    X(K35, getOutOfVehicle, (RetailScriptObject character, bool a, bool b), (character, a, b), \
      (RetailScriptObject{0x1000}, false, true)) \
    X(K35, setFollowTarget, (RetailScriptObject character, RetailScriptObject target), (character, target), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K35, setHealth, (RetailScriptObject character, std::int32_t health), (character, health), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K35, setTarget, (RetailScriptObject character, RetailScriptObject target), (character, target), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K35, setNpcFlags, (RetailScriptObject npc, std::uint32_t flags), (npc, flags), \
      (RetailScriptObject{0x1000}, std::uint32_t(0x80000001u))) \
    X(K35, npcFaction, (RetailScriptObject npc), (npc), (RetailScriptObject{0x1000})) \
    X(K35, setNpcFaction, (RetailScriptObject npc, std::int32_t faction), (npc, faction), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K35, npcCategory, (RetailScriptObject npc), (npc), (RetailScriptObject{0x1000})) \
    X(K35, setNpcSearchOrigin, (RetailScriptObject npc, const RetailScriptVec3 &p), (npc, p), \
      (RetailScriptObject{0x1000}, RetailScriptVec3{2.5f, 3.5f, 4.5f})) \
    X(K35, setNpcChaseVehicle, (RetailScriptObject npc, RetailScriptObject vehicle), (npc, vehicle), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K35, npcSetWeapon, (RetailScriptObject npc, std::int32_t weapon), (npc, weapon), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K35, npcEquipWeapon, (RetailScriptObject npc, bool a, bool b), (npc, a, b), \
      (RetailScriptObject{0x1000}, false, true)) \
    X(K35, npcSetPath, (RetailScriptObject npc, RetailScriptObject path), (npc, path), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K35, npcPath, (RetailScriptObject npc), (npc), (RetailScriptObject{0x1000})) \
    X(K35, npcWaypoint, (RetailScriptObject npc), (npc), (RetailScriptObject{0x1000})) \
    X(K35, npcLoopPath, (RetailScriptObject npc, bool loop), (npc, loop), (RetailScriptObject{0x1000}, false)) \
    X(K35, npcAttackTarget, (RetailScriptObject npc, RetailScriptObject target), (npc, target), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K35, aiAddNpc, (RetailScriptObject npc, std::int32_t state), (npc, state), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K35, aiAddVehicle, (RetailScriptObject vehicle, std::int32_t state), (vehicle, state), \
      (RetailScriptObject{0x1000}, std::int32_t(-101))) \
    X(K35, aiRemoveNpc, (RetailScriptObject npc), (npc), (RetailScriptObject{0x1000})) \
    X(K35, aiRemoveVehicle, (RetailScriptObject vehicle), (vehicle), (RetailScriptObject{0x1000}))

#define K36_ROWS(X) \
    X(K36, sceneNodeVisible, (RetailScriptObject object), (object), (RetailScriptObject{0x1000})) \
    X(K36, playerFlags, (), (), ()) \
    X(K36, setPlayerFlags, (std::uint32_t flags), (flags), (std::uint32_t(0x80000000u))) \
    X(K36, playerAddPhotoTarget, (RetailScriptObject target), (target), (RetailScriptObject{0x1000})) \
    X(K36, playerAttack, (bool flag), (flag), (true)) \
    X(K36, playerCarState, (), (), ()) \
    X(K36, setPlayerCarState, (std::int32_t state), (state), (std::int32_t(-100))) \
    X(K36, playerInitDriving, (bool flag), (flag), (true)) \
    X(K36, playerStopDriving, (std::int32_t carState, bool instant), (carState, instant), (std::int32_t(-100), false)) \
    X(K36, playerFinishedStopDriving, (), (), ()) \
    X(K36, playerSwitchContext, (std::int32_t context, bool flag), (context, flag), (std::int32_t(-100), false)) \
    X(K36, playerAmbientSound, (), (), ()) \
    X(K36, cameraEnterMode, (std::int32_t mode, RetailScriptObject target, float seconds, std::int32_t flag), \
      (mode, target, seconds, flag), (std::int32_t(-100), RetailScriptObject{0x1001}, 3.25f, std::int32_t(-103))) \
    X(K36, unlockWeapon, (std::int32_t weapon), (weapon), (std::int32_t(-100))) \
    X(K36, weaponLimitedTo, (std::int32_t context), (context), (std::int32_t(-100))) \
    X(K36, setFactionAsEnemy, (std::int32_t faction), (faction), (std::int32_t(-100))) \
    X(K36, controlLock, (), (), ()) \
    X(K36, controlUnlock, (), (), ())

#define K37_ROWS(X) \
    X(K37, recordEndChapter, (), (), ()) \
    X(K37, raiseNpcDespawn, (RetailScriptObject npc), (npc), (RetailScriptObject{0x1000})) \
    X(K37, refreshEvents, (), (), ()) \
    X(K37, wantedLevel, (), (), ()) \
    X(K37, raceState, (), (), ()) \
    X(K37, raceReset, (), (), ()) \
    X(K37, raceEvaluate, (), (), ()) \
    X(K37, racePlayerWinner, (), (), ()) \
    X(K37, raceReady, (), (), ()) \
    X(K37, raceGo, (), (), ()) \
    X(K37, raceSetPlayerPath, (RetailScriptObject path), (path), (RetailScriptObject{0x1000})) \
    X(K37, raceAddOpponent, (RetailScriptObject vehicle, RetailScriptObject path, float speed), \
      (vehicle, path, speed), (RetailScriptObject{0x1000}, RetailScriptObject{0x1001}, 3.25f)) \
    X(K37, missionState, (), (), ()) \
    X(K37, missionUpdate, (std::int32_t elapsed), (elapsed), (std::int32_t(-100))) \
    X(K37, missionIdle, (), (), ()) \
    X(K37, missionStart, (std::int32_t id, std::int32_t duration), (id, duration), \
      (std::int32_t(-100), std::int32_t(-101))) \
    X(K37, missionObjective, (std::int32_t textId, bool silent), (textId, silent), (std::int32_t(-100), false)) \
    X(K37, missionOver, (), (), ()) \
    X(K37, missionFail, (), (), ()) \
    X(K37, missionClearConditions, (), (), ()) \
    X(K37, missionRegisterCondition, (const RetailScriptCondition &condition), (condition), \
      (RetailScriptCondition{RetailScriptCondition::Kind::stayBetween, 0x1234, 5, 6, 7.5f, 8.5f})) \
    X(K37, cinematicState, (), (), ()) \
    X(K37, setManagerState, (std::int32_t state), (state), (std::int32_t(-100))) \
    X(K37, tutorialsEnabled, (), (), ()) \
    X(K37, screenPressed, (), (), ()) \
    X(K37, moveObject, (RetailScriptObject object, RetailScriptObject target), (object, target), \
      (RetailScriptObject{0x1000}, RetailScriptObject{0x1001})) \
    X(K37, displayOnMinimap, (RetailScriptObject object, bool visible, bool flag), (object, visible, flag), \
      (RetailScriptObject{0x1000}, false, true)) \
    X(K37, saveGame, (), (), ())

#define K38_ROWS(X) \
    X(K38, setTextId, (std::int32_t slot, std::int32_t textId, std::int32_t *layout), (slot, textId, layout), \
      (std::int32_t(-100), std::int32_t(-101), &layoutWord)) \
    X(K38, setTextString, (std::int32_t slot, const std::string &text), (slot, text), \
      (std::int32_t(-100), std::string("arg1"))) \
    X(K38, textId, (std::int32_t slot), (slot), (std::int32_t(-100))) \
    X(K38, showDialogArrow, (), (), ()) \
    X(K38, hideDialogArrow, (), (), ()) \
    X(K38, dialogBottomLimit, (), (), ()) \
    X(K38, menuPopTo, (const std::string &state, bool a, bool b), (state, a, b), (std::string("arg0"), false, true)) \
    X(K38, menuPopAll, (bool flag), (flag), (true)) \
    X(K38, menuPush, (const std::string &state, bool flag), (state, flag), (std::string("arg0"), false)) \
    X(K38, menuDepth, (), (), ()) \
    X(K38, menuStateDepth, (const std::string &state), (state), (std::string("arg0"))) \
    X(K38, pushBlockingTutorial, (), (), ()) \
    X(K38, hudLimitToWeapon, (std::int32_t weapon), (weapon), (std::int32_t(-100))) \
    X(K38, hudSwitchWeapon, (std::int32_t weapon), (weapon), (std::int32_t(-100))) \
    X(K38, hudShowSpyGauge, (bool show), (show), (true)) \
    X(K38, hudSetSpyGauge, (float fraction), (fraction), (1.25f)) \
    X(K38, hudBlink, (std::int32_t element), (element), (std::int32_t(-100))) \
    X(K38, hudShow, (), (), ()) \
    X(K38, setIntroAnimation, (std::int32_t animation), (animation), (std::int32_t(-100))) \
    X(K38, setDialogCharacterAnimation, (std::int32_t animation), (animation), (std::int32_t(-100))) \
    X(K38, soundStop, (std::int32_t sound, std::int32_t a, std::int32_t fadeMs), (sound, a, fadeMs), \
      (std::int32_t(-100), std::int32_t(-101), std::int32_t(-102))) \
    X(K38, soundPlayEx, (std::int32_t sound, bool loop, float volume, std::int32_t fadeMs, bool flag, float pitch), \
      (sound, loop, volume, fadeMs, flag, pitch), (std::int32_t(-100), false, 3.25f, std::int32_t(-103), true, 6.25f)) \
    X(K38, soundPlayPriority, (std::int32_t sound, bool flag), (sound, flag), (std::int32_t(-100), false))


// A recording method: same name and parameters as the part's (the result type is the RetailScriptHost one).
#define OG270_RECORD(PART, NAME, PARAMS, FORWARD, ARGS)                                                               \
    auto NAME PARAMS -> decltype(std::declval<RetailScriptHost &>().NAME FORWARD) {                                   \
        return record<decltype(std::declval<RetailScriptHost &>().NAME FORWARD)>(#PART, #NAME,                         \
                                                                                std::forward_as_tuple FORWARD);        \
    }

struct RecordingK33 {
    K33_ROWS(OG270_RECORD)
};
struct RecordingK34 {
    K34_ROWS(OG270_RECORD)
};
struct RecordingK35 {
    K35_ROWS(OG270_RECORD)
};
struct RecordingK36 {
    K36_ROWS(OG270_RECORD)
    // Application::GetScreenDimensions 0x2d483d fills its two out-parameters.
    void screenDimensions(std::int32_t &width, std::int32_t &height) {
        calls.push_back("K36 screenDimensions()");
        width = 800;
        height = 480;
    }
};
struct RecordingK37 {
    K37_ROWS(OG270_RECORD)
};
struct RecordingK38 {
    K38_ROWS(OG270_RECORD)
};
using RecordingHost =
    RetailScriptHostFacade<RecordingK33, RecordingK34, RecordingK35, RecordingK36, RecordingK37, RecordingK38>;

std::int32_t layoutWord = 3; // MenuManager::setText's int* layout argument
std::map<std::string, int> rowsPerPart;
std::set<std::string> routedRows;

// One row: the facade call reaches its part once, with the same arguments, and returns the part's result.
template <class F, class Tuple> void verify(const char *part, const char *name, F call, const Tuple &args) {
    calls.clear();
    using R = decltype(call());
    if constexpr (std::is_void_v<R>) {
        call();
    } else {
        const R result = call();
        require(str(result) == str(canned<R>()), std::string(name) + " returns the " + part + " part's result");
    }
    const auto expected = line(part, name, args);
    require(calls.size() == 1 && calls.front() == expected,
            std::string(name) + " reaches " + expected + " once (got " +
                (calls.empty() ? std::string("nothing") : calls.front()) + ")");
    require(routedRows.insert(name).second, std::string(name) + " is routed once");
    ++rowsPerPart[part];
}

#define OG270_VERIFY(PART, NAME, PARAMS, FORWARD, ARGS)                                                               \
    verify(#PART, #NAME, [&] { return host.NAME ARGS; }, std::make_tuple ARGS);

// ---------------------------------------------------------------- owners that throw if touched
[[noreturn]] void untouched(const char *owner) {
    throw std::runtime_error(std::string("owner reached: ") + owner);
}
std::string thrownAny(const std::function<void()> &f) {
    try {
        f();
    } catch (const std::exception &error) {
        return error.what();
    }
    return {};
}
struct StrictOwners final : RetailScriptHostOwners {
    RetailPlayerObject *scriptPlayer() override { untouched("ScriptManager::s_playerTest"); }
    RetailPlayerObject *player() override { untouched("PlayerTest::GetPlayer"); }
    RetailGameObjectManagerLists *gameObjectLists() override { untouched("s_gom"); }
    RetailLevelObjectTables &levelTables() override { untouched("s_type"); }
    RetailAudio &soundManager() override { untouched("SoundManager"); }
    RetailWantedLevelManager &wantedManager() override { untouched("WantedLevelManager"); }
    RetailWantedHost &wantedHost() override { untouched("wanted host"); }
    RetailMission *mission() override { untouched("Mission"); }
    RetailMissionHost &missionHost() override { untouched("mission host"); }
    RetailCameraManager &camera() override { untouched("CameraManager"); }
    RetailWorldWantedTutorial &tutorial() override { untouched("tutorial"); }
};

void routing() {
    RecordingK33 k33;
    RecordingK34 k34;
    RecordingK35 k35;
    RecordingK36 k36;
    RecordingK37 k37;
    RecordingK38 k38;
    StrictOwners owners;
    RecordingHost facade(owners, k33, k34, k35, k36, k38);
    RetailScriptHost &host = facade; // every row through the RetailScriptHost interface

    // A K37 row before bindFlow is the composition error, not a part call.
    calls.clear();
    require(contains(thrownLogic([&] { host.missionIdle(); }), "before bindFlow") && calls.empty(),
            "a K37 row before bindFlow throws");
    facade.bindFlow(k37);
    require(contains(thrownLogic([&] { facade.bindFlow(k37); }), "already bound"), "bindFlow binds once");

    K33_ROWS(OG270_VERIFY)
    K34_ROWS(OG270_VERIFY)
    K35_ROWS(OG270_VERIFY)
    K36_ROWS(OG270_VERIFY)
    K37_ROWS(OG270_VERIFY)
    K38_ROWS(OG270_VERIFY)
    // screenDimensions: the out-parameters come back from the K36 part.
    calls.clear();
    std::int32_t width = -1, height = -1;
    host.screenDimensions(width, height);
    require(calls.size() == 1 && calls.front() == "K36 screenDimensions()" && width == 800 && height == 480,
            "screenDimensions reaches K36 and returns its width / height");
    require(routedRows.insert("screenDimensions").second, "screenDimensions is routed once");
    ++rowsPerPart["K36"];

    const std::map<std::string, int> expected = {{"K33", 31}, {"K34", 22}, {"K35", 26},
                                                 {"K36", 19}, {"K37", 28}, {"K38", 23}};
    require(rowsPerPart == expected, "rows per part: K33 31, K34 22, K35 26, K36 19, K37 28, K38 23");
    require(routedRows.size() == 149, "149 part rows");
}


// ---------------------------------------------------------------- the 33 rows no part owns
// Each row with an argument that stops at its first owner (StrictOwners) or at the NULL handle: {method, call,
// expected stop}. Declaration order.
const std::vector<std::tuple<const char *, void (*)(RetailScriptHost &), const char *>> worldCalls = {
    {"player", [](RetailScriptHost &h) { h.player(); }, "owner reached: ScriptManager::s_playerTest"},
    {"gameObjectByName", [](RetailScriptHost &h) { h.gameObjectByName(std::string("arg0"), false); },
     "owner reached: s_gom"},
    {"objectCategory", [](RetailScriptHost &h) { h.objectCategory(0); }, "on a NULL LevelObject"},
    {"objectName", [](RetailScriptHost &h) { h.objectName(0); }, "on a NULL LevelObject"},
    {"speed", [](RetailScriptHost &h) { h.speed(0); }, "on a NULL LevelObject"},
    {"movementFlags", [](RetailScriptHost &h) { h.movementFlags(0); }, "on a NULL LevelObject"},
    {"walkToLocation", [](RetailScriptHost &h) { h.walkToLocation(0, RetailScriptVec3{2.5f, 3.5f, 4.5f}); },
     "on a NULL LevelObject"},
    {"runToLocation", [](RetailScriptHost &h) { h.runToLocation(0, RetailScriptVec3{2.5f, 3.5f, 4.5f}); },
     "on a NULL LevelObject"},
    {"npcFlags", [](RetailScriptHost &h) { h.npcFlags(0); }, "on a NULL LevelObject"},
    {"npcTagForKill", [](RetailScriptHost &h) { h.npcTagForKill(0, false); }, "on a NULL LevelObject"},
    {"vehicleTagForKill", [](RetailScriptHost &h) { h.vehicleTagForKill(0, false); }, "on a NULL LevelObject"},
    {"checkpointRadius", [](RetailScriptHost &h) { h.checkpointRadius(0); }, "on a NULL LevelObject"},
    {"checkpointMinimumWanted", [](RetailScriptHost &h) { h.checkpointMinimumWanted(0); }, "on a NULL LevelObject"},
    {"checkpointMaximumWanted", [](RetailScriptHost &h) { h.checkpointMaximumWanted(0); }, "on a NULL LevelObject"},
    {"checkpointStopsPlayer", [](RetailScriptHost &h) { h.checkpointStopsPlayer(0); }, "on a NULL LevelObject"},
    {"playerContext", [](RetailScriptHost &h) { h.playerContext(); }, "owner reached: PlayerTest::GetPlayer"},
    {"setPlayerPendingVehicle", [](RetailScriptHost &h) { h.setPlayerPendingVehicle(0); },
     "owner reached: PlayerTest::GetPlayer"},
    {"setPlayerCheckpointObject", [](RetailScriptHost &h) { h.setPlayerCheckpointObject(0); },
     "owner reached: PlayerTest::GetPlayer"},
    {"setSceneCamera", [](RetailScriptHost &h) { h.setSceneCamera(0); }, "owner reached: CameraManager"},
    {"setTouchScreenInputs", [](RetailScriptHost &h) { h.setTouchScreenInputs(true); },
     "owner reached: CameraManager"},
    {"setTutorialIds", [](RetailScriptHost &h) { h.setTutorialIds(1, 2); }, "owner reached: tutorial"},
    {"setSoundUnknown140", [](RetailScriptHost &h) { h.setSoundUnknown140(true); }, "owner reached: SoundManager"},
    {"setWantedLevel", [](RetailScriptHost &h) { h.setWantedLevel(1); }, "owner reached: WantedLevelManager"},
    {"processWantedLevel", [](RetailScriptHost &h) { h.processWantedLevel(); }, "owner reached: WantedLevelManager"},
    {"storeWantedLevel", [](RetailScriptHost &h) { h.storeWantedLevel(); }, "owner reached: WantedLevelManager"},
    {"resetWantedLevel", [](RetailScriptHost &h) { h.resetWantedLevel(); }, "owner reached: WantedLevelManager"},
    {"lockWantedLevel", [](RetailScriptHost &h) { h.lockWantedLevel(0); }, "owner reached: WantedLevelManager"},
    {"unlockWantedLevel", [](RetailScriptHost &h) { h.unlockWantedLevel(); }, "owner reached: WantedLevelManager"},
    {"restoreWantedLevel", [](RetailScriptHost &h) { h.restoreWantedLevel(); }, "owner reached: WantedLevelManager"},
    {"missionLastObjectiveText", [](RetailScriptHost &h) { h.missionLastObjectiveText(); },
     "owner reached: Mission"},
    {"missionMessage", [](RetailScriptHost &h) { h.missionMessage(1); }, "owner reached: Mission"},
    {"missionResumeFadeOut", [](RetailScriptHost &h) { h.missionResumeFadeOut(); }, "owner reached: Mission"},
    {"missionSkipFadeOut", [](RetailScriptHost &h) { h.missionSkipFadeOut(); }, "owner reached: Mission"},
};

void worldRowsBoundary() {
    RecordingK33 k33;
    RecordingK34 k34;
    RecordingK35 k35;
    RecordingK36 k36;
    RecordingK37 k37;
    RecordingK38 k38;
    StrictOwners owners;
    RecordingHost facade(owners, k33, k34, k35, k36, k38);
    facade.bindFlow(k37);
    RetailScriptHost &host = facade;

    const auto &world = RetailScriptHostWorldRows::worldRows();
    require(world.size() == 33 && worldCalls.size() == 33, "33 world rows");
    std::size_t w = 0;
    for (const auto &[method, call, stop] : worldCalls) {
        const auto &row = world[w++];
        require(std::string(row.method) == method, std::string("row ") + method + " in declaration order");
        require(!routedRows.count(method), std::string(method) + " is not also a part row");
        require(contains(row.original, "0x") || contains(row.original, "+") || contains(row.original, "s_type"),
                std::string(method) + " names its original address / field");
        calls.clear();
        const auto message = thrownAny([&] { call(host); });
        require(contains(message, stop), std::string(method) + " stops at " + stop + " (got: " + message + ")");
        require(calls.empty(), std::string(method) + " reaches no part");
    }
    require(w == world.size(), "every world row checked");
    require(routedRows.size() + world.size() == 182, "149 part rows + 33 world rows = the 182 RetailScriptHost rows");
}

// ---------------------------------------------------------------- production parts
// Part owners that throw if a part reaches them: the NULL-handle rows below stop in the part before any owner call.
struct Objects final : RetailScriptObjectsOwners {
    RetailGameObjectManagerLists *gameObjectLists() override { untouched("s_gom"); }
    RetailActorAnimationGlobals &animation() override { untouched("s_timelineController"); }
    std::array<float, 3> cameraPosition() override { untouched("camera"); }
    RetailMiniMap *minimap() override { untouched("MiniMap"); }
    RetailLock &lock() override { untouched("Lock"); }
    std::int32_t lrand48() override { untouched("lrand48"); }
    RetailLevelObjectKindsGlobals &kindGlobals() override { untouched("kind globals"); }
};
struct VehicleCallees final : RetailSpawnVehicleCallees {
    void clean(RetailVehicle &) override { untouched("Vehicle::clean"); }
    void setSpeed(RetailVehicle &) override { untouched("Vehicle::setSpeed"); }
};
struct PhysicCallees final : RetailSpawnPhysicCallees {
    void init(RetailLevelObject &, std::uint16_t, std::uint16_t, const RetailSpawnVector &) override {
        untouched("PhysicAttributes::Init");
    }
    float height(RetailLevelObject &, const RetailSpawnVector &) override { untouched("GetHeight"); }
};
struct Npcs final : RetailScriptNpcsOwners {
    RetailAiManager &aiManager() override { untouched("AIManager"); }
    RetailAiNpcBinding &npcAi(RetailNpc &) override { untouched("npcAi"); }
    RetailAiVehicle &vehicleAi(RetailVehicle &) override { untouched("vehicleAi"); }
    RetailLevelObject *objectVehicle(RetailCharacter &) override { untouched("objectVehicle"); }
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override { untouched("npcVehicle"); }
    void getOutOfVehicle(RetailNpc &, bool, bool) override { untouched("getOutOfVehicle"); }
    RetailGameObjectManagerLists *gameObjectLists() override { untouched("s_gom"); }
};
struct Player final : RetailScriptPlayerOwners {
    RetailPlayerObject *player() override { untouched("GetPlayer"); }
    RetailControlManager &controls() override { untouched("CControlManager"); }
    RetailControlHost &controlHost() override { untouched("RetailControlHost"); }
    RetailCameraManager &camera() override { untouched("CameraManager"); }
    RetailPlayerCameraHost &cameraHost() override { untouched("camera host"); }
    RetailWeaponManager *weapons() override { untouched("WeaponManager"); }
    RetailFactions &factions() override { untouched("Factions"); }
    std::array<std::int32_t, 2> screenDimensions() override { untouched("GetScreenDimensions"); }
};
struct Ui final : RetailScriptUiOwners {
    RetailMenuManager &menu() override { untouched("MenuManager"); }
    RetailWorldWantedTutorial &tutorial() override { untouched("tutorial"); }
    RetailWorldHud &hud() override { untouched("CHudManager"); }
    RetailWeaponManager *weaponManager() override { untouched("WeaponManager"); }
    RetailWorldSound &sound() override { untouched("SoundManager"); }
    RetailAnimObject *introAnimation() override { untouched("+0x28"); }
    RetailAnimObject *characterAnimation() override { untouched("+0x38"); }
};

void production() {
    Objects objectOwners;
    VehicleCallees vehicleCallees;
    PhysicCallees physicCallees;
    Npcs npcOwners;
    Player playerOwners;
    Ui uiOwners;
    StrictOwners worldOwners;
    RetailWorldScriptObjects k33(objectOwners);
    RetailWorldScriptVehicles k34(RetailScriptVehicleOwners{[]() -> RetailGameObjectManagerLists * {
                                                                untouched("s_gom");
                                                            },
                                                            vehicleCallees, physicCallees});
    RetailWorldScriptNpcs k35(npcOwners);
    RetailWorldScriptPlayer k36(playerOwners);
    RetailWorldScriptUi k38(uiOwners);
    RetailWorldScriptHost facade(worldOwners, k33, k34, k35, k36, k38);
    RetailScriptHost &host = facade;

    const std::vector<std::tuple<const char *, std::function<void()>, const char *>> rows = {
        {"K33 isEnabled", [&] { host.isEnabled(0); }, "LevelObject::isEnabled 0x31683d on a NULL LevelObject"},
        {"K33 setPosition", [&] { host.setPosition(0, {}); }, "LevelObject vt+0x40 SetPosition on a NULL LevelObject"},
        {"K34 vehicleFlags", [&] { host.vehicleFlags(0); }, "Vehicle +344 on a NULL LevelObject"},
        {"K34 initPhysics", [&] { host.initPhysics(0, 0, 0, {}); }, "PhysicAttributes::Init 0x3200f9 on a NULL"},
        {"K35 vehicle", [&] { host.vehicle(0); }, "Character vt+0xbc getVehicle on a NULL LevelObject"},
        {"K35 npcSetWeapon", [&] { host.npcSetWeapon(0, 1); }, "NPC::SetWeapon 0x2fda11"},
        {"K36 sceneNodeVisible", [&] { host.sceneNodeVisible(0); }, "Script WaitEscape (LevelObject +0x14) on a NULL"},
        {"K38 hudShowSpyGauge", [&] { host.hudShowSpyGauge(true); }, "CHudManager::showSpyGauge(true) 0x323841"},
    };
    for (const auto &[row, call, needle] : rows) {
        const auto message = thrownLogic(call);
        require(contains(message, needle), std::string(row) + " reaches the real part (got: " + message + ")");
    }
    // The K37 part is bound by the session (OG-280) over RetailScriptFlowFacadeWorld(facade, session).
    require(contains(thrownLogic([&] { host.raceState(); }), "before bindFlow"),
            "production K37 rows wait for bindFlow");
    require(contains(thrownAny([&] { host.player(); }), "owner reached: ScriptManager::s_playerTest"),
            "production world row player() reaches RetailScriptHostOwners");
    require(contains(thrownLogic([&] { host.speed(0); }), "LevelObject vt+0x58 GetSpeed on a NULL LevelObject"),
            "production world row speed() on a NULL handle");
}

// ---------------------------------------------------------------- OG-292: the world rows over native owners
// The oracle: the original ARM bodies under unicorn (port/build/reviews/OG-298/work/og298_oracle.py).
struct OracleLine {
    const char *section;
    const char *line;
};
const OracleLine oracle[] = {
#include "world_host_script_facade_original.inc"
};
std::vector<std::string> oracleRows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : oracle)
        if (section == row.section)
            out.emplace_back(row.line);
    if (out.empty())
        throw std::runtime_error("no oracle section " + section);
    return out;
}
std::string oracleResult(const std::string &section) {
    for (const auto &line : oracleRows(section))
        if (line.rfind("= ", 0) == 0)
            return line.substr(2);
    throw std::runtime_error("no oracle result row in " + section);
}
std::string hex(std::uint32_t v) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, v ? "%#x" : "0x0", v);
    return buffer;
}

// Fixtures: the shared K33 rig (tests/world_host_script_rig.h).
using namespace script_rig;

// MenuManager::setTutorialIds' owner: the arguments in call order.
struct Tutorial final : RetailWorldWantedTutorial {
    std::vector<std::pair<std::int32_t, std::int32_t>> ids;
    void setTutorialIds(std::int32_t first, std::int32_t second) override { ids.emplace_back(first, second); }
    void pushBlockingTutorial() override { throw std::logic_error("pushBlockingTutorial is not a world row"); }
};
// The GLMediaPlayer backend (SoundManager +0x8c is RetailAudio's own word; nothing here plays).
struct SilentMedia final : RetailMediaBackend {
    void playBig(unsigned, float, bool) override { throw std::logic_error("playBig"); }
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override {}
    void stopAll() override {}
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0.f; }
    void pump() override {}
};
// Mission.cpp's callees: Mission::message's bracketed playEx(224) is recorded; the rest are not reached.
struct MissionHost final : RetailMissionHost {
    std::vector<std::string> log;
    [[noreturn]] static void unreached(const char *name) {
        throw std::logic_error(std::string("RetailMissionHost::") + name + " is not reached by the world rows");
    }
    void clearInCutscene() override { unreached("clearInCutscene"); }
    void sampleAndSave() override { unreached("sampleAndSave"); }
    void setText(int32_t, int32_t) override { unreached("setText"); }
    void setTouchScreenInputs(bool) override { unreached("setTouchScreenInputs"); }
    void loadIntroSprite(const std::string &) override { unreached("loadIntroSprite"); }
    void setIntroAnimation(int32_t) override { unreached("setIntroAnimation"); }
    void restartIntroAnimation() override { unreached("restartIntroAnimation"); }
    int32_t introAnimation() override { unreached("introAnimation"); }
    bool introAnimationOver() override { unreached("introAnimationOver"); }
    void updateIntroAnimation(int32_t) override { unreached("updateIntroAnimation"); }
    void drawIntroAnimation() override { unreached("drawIntroAnimation"); }
    void soundStop(int32_t) override { unreached("soundStop"); }
    void playPriorityAudio(int32_t) override { unreached("playPriorityAudio"); }
    void playSound(int32_t sound, bool loop) override {
        log.push_back("playSound " + std::to_string(sound) + " loop=" + std::to_string(loop));
    }
    bool hudVisible() override { unreached("hudVisible"); }
    void hideHud() override { unreached("hideHud"); }
    void showHud() override { unreached("showHud"); }
    void resetWantedLevel() override { unreached("resetWantedLevel"); }
    bool screenPressed() override { unreached("screenPressed"); }
    bool blockingCommandsSkipped() override { unreached("blockingCommandsSkipped"); }
    bool inCinematic() override { unreached("inCinematic"); }
    void unloadAllSounds() override { unreached("unloadAllSounds"); }
    void clearPhotoTargets() override { unreached("clearPhotoTargets"); }
    void addCash(int32_t, int32_t) override { unreached("addCash"); }
    void recordMissionCash(int32_t) override { unreached("recordMissionCash"); }
    void recordMissionEnded() override { unreached("recordMissionEnded"); }
    int32_t ambientSound() override { unreached("ambientSound"); }
    bool evaluateCondition(int32_t, int32_t) override { unreached("evaluateCondition"); }
    int32_t conditionCause(int32_t) override { unreached("conditionCause"); }
    void drawCondition(int32_t) override { unreached("drawCondition"); }
    void deleteCondition(int32_t) override { unreached("deleteCondition"); }
    std::array<int32_t, 2> screenDimensions() override { unreached("screenDimensions"); }
    void drawRectangle(uint8_t, int32_t, int32_t) override { unreached("drawRectangle"); }
};

struct Rig : ScriptRigBase {
    RetailTransformation &transformation(std::int32_t meta) {
        RetailMarkerRecord record;
        record.basic = basic(meta, 0, -1);
        auto &t = make<RetailTransformation>(kinds);
        t.load(std::move(record));
        return t;
    }
    RetailCheckpointObject &checkpoint(std::int32_t meta, std::int32_t radius, std::int32_t minimum,
                                       std::int32_t maximum, bool stops) {
        RetailCheckpointRecord record;
        record.marker.basic = basic(meta, 0, -1);
        record.unknown88 = radius;
        record.unknown84 = minimum;
        record.unknown80 = maximum;
        record.unknown92 = stops;
        auto &c = make<RetailCheckpointObject>(kinds);
        c.load(std::move(record));
        return c;
    }
};
RetailScriptObject handle(const RetailLevelObject &o) { return RetailWorldScriptGame::handle(&o); }

// RetailScriptHostOwners over the rig's native owners.
struct RigOwners final : RetailScriptHostOwners {
    Rig &rig;
    RetailPlayerObject *scriptPlayerTest = nullptr; // ScriptManager::s_playerTest (bound by the test)
    RetailPlayerObject *playerTest = nullptr;       // PlayerTest::GetPlayer
    RetailGameObjectManagerLists *gom = nullptr;
    RetailAudio audio{std::vector<std::string>(8, "sound_wav"), std::make_unique<SilentMedia>()};
    RetailWantedLevelManager wanted;
    RetailWantedTestHost wantedWorld;
    RetailMissionTextState text;
    std::unique_ptr<RetailMission> missionObject;
    MissionHost missionWorld;
    RetailCameraManager cameraManager;
    Tutorial tutorialOwner;
    explicit RigOwners(Rig &r) : rig(r) {}
    RetailPlayerObject *scriptPlayer() override { return scriptPlayerTest; }
    RetailPlayerObject *player() override { return playerTest; }
    RetailGameObjectManagerLists *gameObjectLists() override { return gom; }
    RetailLevelObjectTables &levelTables() override { return rig.tables; }
    RetailAudio &soundManager() override { return audio; }
    RetailWantedLevelManager &wantedManager() override { return wanted; }
    RetailWantedHost &wantedHost() override { return wantedWorld; }
    RetailMission *mission() override { return missionObject.get(); }
    RetailMissionHost &missionHost() override { return missionWorld; }
    RetailCameraManager &camera() override { return cameraManager; }
    RetailWorldWantedTutorial &tutorial() override { return tutorialOwner; }
};

// The parts are not reached by the world rows: the recording parts would record them.
struct WorldRig {
    Rig rig;
    RigOwners owners{rig};
    RecordingK33 k33;
    RecordingK34 k34;
    RecordingK35 k35;
    RecordingK36 k36;
    RecordingK38 k38;
    RecordingHost facade{owners, k33, k34, k35, k36, k38};
    RetailScriptHost &host = facade;
};

void worldLookup(WorldRig &w) {
    auto &h = w.host;
    auto &rig = w.rig;
    calls.clear();
    // ScriptManager::findObject 0x33ed19 "Player": NULL s_playerTest stays NULL, else its LevelObject base (+4).
    require(oracleResult("findObject Player s_playerTest=NULL") == "NULL" && h.player() == 0,
            "player() with a NULL ScriptManager::s_playerTest");
    w.owners.scriptPlayerTest = rig.player.get();
    require(oracleResult("findObject Player s_playerTest=set") == "+4" &&
                h.player() == handle(static_cast<const RetailLevelObject &>(*rig.player)),
            "player() is the RetailLevelObject base of ScriptManager::s_playerTest");
    // GameObjectManager::GetGameObjectByName 0x315069: s_gom NULL is the original NULL dereference.
    require(contains(thrownLogic([&] { h.gameObjectByName("K40", false); }), "NULL GameObjectManager::s_gom"),
            "gameObjectByName before GameObjectManager::Setup");
    w.owners.gom = &rig.gom;
    // The list order of the original (GameObjectManager::Add names the lists: selector -> embedded list).
    std::map<std::string, std::string> listOfOffset;
    for (int selector : {0, 1, 2})
        listOfOffset[oracleResult("gomAdd selector=" + std::to_string(selector))] = "list" + std::to_string(selector);
    require(listOfOffset.size() == 3, "GameObjectManager::Add: three distinct lists");
    std::vector<int> order;
    for (const auto &line : oracleRows("findObject car01 hit=none respawnDead=0"))
        if (line.rfind("GameObjectList::GetGameObjectByName list", 0) == 0)
            order.push_back(line[40] - '0');
    require(order == std::vector<int>{0, 2, 1}, "the original searches lists 0, 2, 1");
    require(contains(oracleRows("findObject car01 hit=none respawnDead=1")[0], "flag=1 respawnDead=1"),
            "the original passes flag true and respawnDead");
    // Same name in two lists: the first list of the original order wins.
    std::int32_t meta = 40;
    for (auto [a, b] : {std::pair{0, 1}, std::pair{0, 2}, std::pair{1, 2}}) {
        auto &first = rig.transformation(meta);
        auto &second = rig.transformation(meta);
        rig.gom.add(first, a);
        rig.gom.add(second, b);
        const auto rank = [&](int list) { return std::find(order.begin(), order.end(), list) - order.begin(); };
        const auto *expected = rank(a) < rank(b) ? &first : &second;
        char name[8];
        std::snprintf(name, sizeof name, "K%02d", meta);
        require(h.gameObjectByName(name, false) == handle(*expected),
                std::string("gameObjectByName ") + name + " in lists " + std::to_string(a) + " and " +
                    std::to_string(b) + " returns the original order's first");
        // A single hit in each list (oracle hit=listN: "= found").
        for (int hit : {a, b})
            require(oracleResult("findObject car01 hit=list" + std::to_string(hit) + " respawnDead=0") == "found",
                    "oracle hit in list" + std::to_string(hit));
        ++meta;
    }
    require(oracleResult("findObject car01 hit=none respawnDead=0") == "NULL" && h.gameObjectByName("K99", false) == 0,
            "gameObjectByName of an absent name is NULL");
    // respawnDead on an object that is not a dead Vehicle returns it (GameObjectList::GetGameObjectByName 0x314db9).
    require(h.gameObjectByName("K40", true) != 0, "gameObjectByName respawnDead of a live object");

    // LevelObject::s_type[+0x24]: the session's tables over the cached metatype byte.
    // (A metatype no listed object has: the GameObjectManager decrements s_type of listed objects on removal.)
    auto &marker = rig.transformation(60);
    auto &category = rig.tables.category[marker.cachedMetatype()];
    const auto loaded = category;
    require(h.objectCategory(handle(marker)) == loaded && loaded == 5, "objectCategory is the Load's s_type entry");
    category = 13;
    require(h.objectCategory(handle(marker)) == 13, "objectCategory reads s_type[+0x24]");
    category = -1;
    require(h.objectCategory(handle(marker)) == -1, "objectCategory of an unset s_type entry");
    category = loaded;
    require(h.objectCategory(handle(*rig.player)) == rig.tables.category[rig.player->cachedMetatype()],
            "objectCategory of the Player (no GameObjectManager list needed)");
    // LevelObject +0x1c: the Load name; a NULL name is "no name" (WaitStolen 0x33a2ca).
    require(h.objectName(handle(marker)) == std::optional<std::string>("K60"), "objectName is the +0x1c name");
    require(h.objectName(handle(*rig.player)) ==
                (rig.player->name() ? std::optional<std::string>(rig.player->name()) : std::nullopt),
            "objectName of the Player");
    require(calls.empty(), "the lookup rows reach no part");
}

void worldCharacters(WorldRig &w) {
    auto &h = w.host;
    auto &rig = w.rig;
    calls.clear();
    auto &marker = rig.transformation(42);
    // Character +0xec (PlayerTest flags240): RetailCharacter::movementState().movementFlags.
    auto &m = rig.player->movementState();
    const auto saved = m.movementFlags;
    m.movementFlags = 0x1401;
    require(h.movementFlags(handle(*rig.player)) == 0x1401, "movementFlags is Character +0xec");
    m.movementFlags = saved;
    require(contains(thrownLogic([&] { h.movementFlags(handle(marker)); }), "not a Character"),
            "movementFlags of a Transformation throws");
    // NPC +0x164.
    auto &npc = rig.make<RetailNpc>(rig.npcWorld);
    npc.flags356Word() = 0x4000;
    require(h.npcFlags(handle(npc)) == 0x4000, "npcFlags is NPC +0x164");
    require(contains(thrownLogic([&] { h.npcFlags(handle(*rig.player)); }), "not a NPC"),
            "npcFlags of the Player throws");
    // NPC::tagForKill 0x2fd661 against the original.
    npc.flags356Word() = 0x00100001;
    npc.storeFlags4(0x401);
    rig.npcHost.log.clear();
    h.npcTagForKill(handle(npc), false);
    {
        const auto r = oracleRows("npcTagForKill tag=0");
        require(r[0] == rig.npcHost.log.at(0) && r[1] == "showHighlight npc -1" && rig.npcHost.log.size() == 1,
                "npcTagForKill(false): displayOnMinimap(false, true), showHighlight(-1)");
        require(r[2] == "= +0x164 " + hex(npc.flags356Value()) + " +4 " + hex(npc.flags()),
                "npcTagForKill(false) words");
    }
    // tagForKill(true): the stores and displayOnMinimap(true, true), then showHighlight(0), whose icon path the
    // native RetailLevelObject rejects (its own explicit stop).
    npc.flags356Word() = 0x1;
    rig.npcHost.log.clear();
    const auto message = thrownAny([&] { h.npcTagForKill(handle(npc), true); });
    {
        const auto r = oracleRows("npcTagForKill tag=1");
        require(!message.empty() && rig.npcHost.log.size() == 1 && r[0] == rig.npcHost.log[0] &&
                    r[1] == "showHighlight npc 0" && r[2] == "= +0x164 " + hex(npc.flags356Value()) + " +4 " +
                                                                 hex(npc.flags()),
                "npcTagForKill(true) words and displayOnMinimap before showHighlight(0)'s stop (got: " + message +
                    ")");
    }
    // Character vt+0xd0 / vt+0xd4: the NPC overrides (0x2fd7c5 / 0x2fd789) write NPC +0x164 first.
    npc.flags356Word() = 0xffffffffu;
    thrownAny([&] { h.walkToLocation(handle(npc), {100.f, 200.f, 0.f}); });
    require(npc.flags356Value() == ((0xffffffffu & 0xffffbfe1u) | 1u), "walkToLocation reaches NPC::walkToLocation");
    npc.flags356Word() = 0xffffffffu;
    thrownAny([&] { h.runToLocation(handle(npc), {100.f, 200.f, 0.f}); });
    require(npc.flags356Value() == ((0xffffffffu & 0xffffbfe2u) | 2u), "runToLocation reaches NPC::runToLocation");
    require(contains(thrownLogic([&] { h.walkToLocation(handle(marker), {}); }), "not a Character"),
            "walkToLocation of a Transformation throws");
    require(contains(thrownLogic([&] { h.vehicleTagForKill(handle(npc), true); }), "not a Vehicle"),
            "vehicleTagForKill of an NPC throws");
    require(calls.empty(), "the Character rows reach no part");
}

// OG-298: LevelObject vt+0x58 GetSpeed through each class's LevelObject vtable slot (the oracle calls the slot the
// ELF's vtable holds, on an object whose +976 word is the speed), and Vehicle::tagForKill 0x30a8f5.
std::uint32_t bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, sizeof word);
    return word;
}
void worldSpeedAndVehicleTag(WorldRig &w) {
    auto &h = w.host;
    auto &rig = w.rig;
    calls.clear();
    auto &vehicle = rig.make<RetailVehicle>(rig.level, rig.box2d, rig.vehicleHost);
    auto &npc = rig.make<RetailNpc>(rig.npcWorld);
    RetailSceneCameraRecord record;
    record.basic = basic(52, 0, -1, {1.f, 2.f, 3.f});
    auto &scene = rig.make<RetailSceneCameraObject>(rig.kinds);
    scene.load(std::move(record));
    const std::vector<std::pair<const char *, const RetailLevelObject *>> objects = {
        {"Transformation", &rig.transformation(50)},
        {"Checkpoint", &rig.checkpoint(51, 10, -1, -1, false)},
        {"NPC", &npc},
        {"PlayerTest", rig.player.get()},
        {"SceneCamera", &scene},
        {"Vehicle", &vehicle},
    };
    for (const auto &[label, speed] : {std::pair{"0.0", 0.0f}, std::pair{"13.75", 13.75f}, std::pair{"-7.5", -7.5f}}) {
        RetailVehicleControls controls;
        controls.speed = speed; // Vehicle +976
        vehicle.applyControls(controls);
        for (const auto &[kind, object] : objects) {
            const std::string section = std::string("GetSpeed ") + kind + " speed=" + label;
            const auto expected = oracleResult(section);
            const bool vehicleSlot = expected.rfind("_ZNK7Vehicle8GetSpeedEv ", 0) == 0;
            require(vehicleSlot == (object == &vehicle) &&
                        (vehicleSlot || expected.rfind("_ZNK11LevelObject8GetSpeedEv ", 0) == 0),
                    section + ": only the Vehicle overrides vt+0x58");
            const auto native = bits(h.speed(handle(*object)));
            char word[16];
            std::snprintf(word, sizeof word, "0x%08x", native);
            require(expected.substr(expected.find(' ') + 1) == word, section + " (native " + word + ")");
        }
    }
    // The base slot for every LevelObject class the oracle lists without a native fixture here.
    for (const char *kind : {"LevelObject", "Path", "Shop", "Item", "Weapon", "Rocket", "Character"})
        require(oracleResult(std::string("GetSpeed ") + kind + " speed=13.75") ==
                    "_ZNK11LevelObject8GetSpeedEv 0x00000000",
                std::string(kind) + " keeps LevelObject::GetSpeed 0x2f1431");

    // Vehicle::tagForKill(false): +344 &= ~(1 << 25), displayOnMinimap(false, true), showHighlight(-1).
    vehicle.aiFlags() = 0x02010010u;
    vehicle.storeFlags4(0x401);
    rig.vehicleHost.log.clear();
    h.vehicleTagForKill(handle(vehicle), false);
    {
        const auto r = oracleRows("vehicleTagForKill tag=0");
        require(r[0] == rig.vehicleHost.log.at(0) && r[1] == "showHighlight vehicle -1" &&
                    rig.vehicleHost.log.size() == 1,
                "vehicleTagForKill(false): displayOnMinimap(false, true), showHighlight(-1)");
        require(r[2] == "= +344 " + hex(vehicle.driveFlags()) + " +4 " + hex(vehicle.flags()),
                "vehicleTagForKill(false) words");
    }
    // tag(true): +344 |= 1 << 25, +4 |= 4, displayOnMinimap(true, true), then showHighlight(0) (OG-282's icon >= 0
    // path). Without LevelObject::loadHighlights tables the s_highlights read is RetailLevelObject's own stop, after
    // the words and displayOnMinimap.
    vehicle.aiFlags() = 0x00010010u;
    vehicle.storeFlags4(0x401);
    rig.vehicleHost.log.clear();
    const auto message = thrownLogic([&] { h.vehicleTagForKill(handle(vehicle), true); });
    const auto r = oracleRows("vehicleTagForKill tag=1");
    require(r.size() == 3 && r[1] == "showHighlight vehicle 0", "oracle: displayOnMinimap, then showHighlight(0)");
    require(contains(message, "this highlight host owns no highlight tables") && rig.vehicleHost.log.size() == 1 &&
                r[0] == rig.vehicleHost.log[0] &&
                r[2] == "= +344 " + hex(vehicle.driveFlags()) + " +4 " + hex(vehicle.flags()),
            "vehicleTagForKill(true) words and displayOnMinimap before the s_highlights stop (got: " + message + ")");
    // With the tables (and the rig Vehicle's NULL scene node): showHighlight(0) stores s_highlightsIcons[0] to +44
    // and returns at 0x316d38 (no grab), so tag(true) completes with the oracle's words.
    RetailLevelObjectHighlights tables;
    tables.pools = {7};
    tables.icons = {3};
    tables.loaded = true;
    rig.targets.highlights = &tables;
    vehicle.aiFlags() = 0x00010010u;
    vehicle.storeFlags4(0x401);
    vehicle.showHighlight(-1); // no highlight: returns; +44 untouched
    rig.vehicleHost.log.clear();
    h.vehicleTagForKill(handle(vehicle), true);
    require(rig.vehicleHost.log.size() == 1 && r[0] == rig.vehicleHost.log[0] &&
                r[2] == "= +344 " + hex(vehicle.driveFlags()) + " +4 " + hex(vehicle.flags()) &&
                vehicle.highlightIcon() == 3 && vehicle.highlightNode() == nullptr,
            "vehicleTagForKill(true) completes: words, displayOnMinimap, showHighlight(0) +44 = s_highlightsIcons[0]");
    rig.targets.highlights = nullptr;
    // Leave the vehicle untagged with its highlight returned (its destructor's +344 0x10000 path).
    vehicle.aiFlags() = 0;
    require(contains(thrownLogic([&] { h.vehicleTagForKill(handle(npc), false); }), "not a Vehicle"),
            "vehicleTagForKill of an NPC throws");
    require(calls.empty(), "speed / vehicleTagForKill reach no part");
}

void worldCheckpoints(WorldRig &w) {
    auto &h = w.host;
    auto &rig = w.rig;
    // Checkpoint::Load 0x2f7601: radius (+0x54) = unknown88, +0x58 = unknown84, +0x5c = unknown80, +0x60 = unknown92.
    auto &c = rig.checkpoint(43, 750, 1, 3, true);
    require(h.checkpointRadius(handle(c)) == 750 && h.checkpointMinimumWanted(handle(c)) == 1 &&
                h.checkpointMaximumWanted(handle(c)) == 3 && h.checkpointStopsPlayer(handle(c)),
            "checkpoint rows read the Load fields");
    auto &d = rig.checkpoint(44, 0, -1, -1, false);
    require(h.checkpointRadius(handle(d)) == 0 && h.checkpointMinimumWanted(handle(d)) == -1 &&
                h.checkpointMaximumWanted(handle(d)) == -1 && !h.checkpointStopsPlayer(handle(d)),
            "checkpoint rows of the -1 / false record");
    auto &marker = rig.transformation(45);
    require(contains(thrownLogic([&] { h.checkpointRadius(handle(marker)); }), "not a Checkpoint"),
            "checkpointRadius of a Transformation throws");
}

void worldPlayer(WorldRig &w) {
    auto &h = w.host;
    auto &rig = w.rig;
    calls.clear();
    require(contains(thrownLogic([&] { h.playerContext(); }), "NULL PlayerTest::GetPlayer"),
            "playerContext with a NULL Player");
    w.owners.playerTest = rig.player.get();
    require(h.playerContext() == 0, "playerContext is +0x1ac (context 0)");
    rig.context = 1;
    require(h.playerContext() == 1, "playerContext reads the context word");
    rig.context = 0;
    auto &car = rig.transformation(46);
    auto &target = rig.checkpoint(47, 100, -1, -1, false);
    h.setPlayerPendingVehicle(handle(car));
    h.setPlayerCheckpointObject(handle(target));
    auto &state = rig.player->scriptState();
    auto &words = rig.player->objectWords();
    require(state.nearVehicle && state.moveToTarget && words.object(state.nearVehicle, "test") == &car &&
                words.object(state.moveToTarget, "test") == &target,
            "+0x138 / +0x170 store the objects (by identity, OG-255)");
    // OG-255: an unnamed object (SpawnGameObject 0x315a15 deletes spawned names) is stored like a named one.
    auto &unnamed = rig.transformation(48);
    unnamed.releaseName(); // what spawnGameObject leaves (delete[] name)
    h.setPlayerPendingVehicle(handle(unnamed));
    require(unnamed.name() == nullptr && words.object(state.nearVehicle, "test") == &unnamed,
            "+0x138 stores an unnamed object");
    // WaitCheckpoint's tail (0x33b82e / 0x33b836): both NULL.
    h.setPlayerCheckpointObject(0);
    h.setPlayerPendingVehicle(0);
    require(!state.nearVehicle && !state.moveToTarget, "+0x138 / +0x170 NULL stores");
    require(calls.empty(), "the PlayerTest rows reach no part");
}

void worldCameraMenuSound(WorldRig &w) {
    auto &h = w.host;
    auto &rig = w.rig;
    auto &camera = w.owners.cameraManager;
    // CameraManager::setSceneCamera 0x331ddd: +0xac (NULL / the SceneCamera of the object).
    RetailSceneCameraRecord record;
    record.basic = basic(48, 0, -1, {10.f, 20.f, 30.f});
    record.unknown88 = {4, 5, 6};
    auto &scene = rig.make<RetailSceneCameraObject>(rig.kinds);
    scene.load(std::move(record));
    h.setSceneCamera(handle(scene));
    require(oracleResult("setSceneCamera camera") == "+0xac argument" && camera.sceneCamera &&
                camera.sceneCamera->position == scene.sceneCamera().position &&
                camera.sceneCamera->lookAt == scene.sceneCamera().lookAt,
            "setSceneCamera stores the SceneCamera");
    h.setSceneCamera(0);
    require(oracleResult("setSceneCamera NULL") == "+0xac NULL" && !camera.sceneCamera, "setSceneCamera(NULL)");
    require(contains(thrownLogic([&] { h.setSceneCamera(handle(rig.transformation(49))); }), "not a SceneCamera"),
            "setSceneCamera of a Transformation throws");
    for (int enabled : {0, 1}) {
        h.setTouchScreenInputs(enabled != 0);
        require(oracleResult("setTouchScreenInputs " + std::to_string(enabled)) ==
                    "+0x98 " + std::to_string(camera.touchScreenInputs),
                "setTouchScreenInputs " + std::to_string(enabled));
    }
    // MenuManager::setTutorialIds 0x2e3e8d: (first, second) to +0x48 / +0x4c.
    h.setTutorialIds(0x3074, 0x3075);
    require(oracleResult("setTutorialIds 0x3074 0x3075") == "+0x48 " + hex(std::uint32_t(w.owners.tutorialOwner.ids.at(0).first)) +
                                                              " +0x4c " + hex(std::uint32_t(w.owners.tutorialOwner.ids.at(0).second)),
            "setTutorialIds keeps the argument order");
    // SoundManager +0x8c.
    h.setSoundUnknown140(true);
    require(w.owners.audio.unknown140(), "setSoundUnknown140(true)");
    h.setSoundUnknown140(false);
    require(!w.owners.audio.unknown140(), "setSoundUnknown140(false)");
}

void worldWanted(WorldRig &w) {
    auto &h = w.host;
    auto &m = w.owners.wanted;
    h.setWantedLevel(3);
    require(m.level == 3, "setWantedLevel is the +8 store");
    m.previousLevel = 2;
    m.crimeCount = 7;
    m.assaultCount = 9;
    h.storeWantedLevel();
    require(oracleResult("storeWantedLevel 3 2 7 9") ==
                "+0x18 " + std::to_string(m.savedLevel) + " " + std::to_string(m.savedPreviousLevel) + " " +
                    std::to_string(m.savedCrimeCount) + " " + std::to_string(m.savedAssaultCount),
            "storeWantedLevel");
    for (int value : {-1, 0, 4}) {
        m.previousLevel = 2;
        m.locked = false;
        h.lockWantedLevel(value);
        require(oracleResult("lockWantedLevel " + std::to_string(value)) ==
                    "+0xc " + std::to_string(m.previousLevel) + " +0x4f " + std::to_string(m.locked),
                "lockWantedLevel " + std::to_string(value));
    }
    h.unlockWantedLevel();
    require(oracleResult("unlockWantedLevel") == "+0x4f " + std::to_string(m.locked), "unlockWantedLevel");
    // The three calls that take the K32 wanted host: the owner's own body over the same host (a copy run directly
    // must end in the same words and raise the same events).
    const auto compare = [&](const char *name, auto row, auto direct) {
        RetailWantedLevelManager copy = m;
        RetailWantedTestHost copyHost = w.owners.wantedWorld;
        row();
        direct(copy, copyHost);
        require(copy.level == m.level && copy.previousLevel == m.previousLevel && copy.crimeCount == m.crimeCount &&
                    copy.locked == m.locked && copyHost.raised == w.owners.wantedWorld.raised &&
                    copyHost.meterLevel == w.owners.wantedWorld.meterLevel,
                std::string(name) + " is the WantedLevelManager body over the wanted host");
    };
    m.level = 2;
    compare("processWantedLevel", [&] { h.processWantedLevel(); },
            [](RetailWantedLevelManager &c, RetailWantedTestHost &x) { c.processWantedLevel(x); });
    require(w.owners.wantedWorld.meterLevel == 2, "processWantedLevel reached the wanted host's meter");
    compare("resetWantedLevel", [&] { h.resetWantedLevel(); },
            [](RetailWantedLevelManager &c, RetailWantedTestHost &x) { c.resetWantedLevel(x); });
    compare("restoreWantedLevel", [&] { h.restoreWantedLevel(); },
            [](RetailWantedLevelManager &c, RetailWantedTestHost &x) { c.restoreWantedLevel(x); });
}

void worldMission(WorldRig &w) {
    auto &h = w.host;
    auto &o = w.owners;
    // ScriptManager +0x3c NULL: message / resume / skip make no call; getLastObjectiveText dereferences NULL.
    h.missionMessage(0x3021);
    h.missionResumeFadeOut();
    h.missionSkipFadeOut();
    require(oracleResult("message mission=0 id=12321") == "calls 0" &&
                oracleResult("skipFadeOut mission=0") == "+0xf1 none" && o.missionWorld.log.empty(),
            "the Mission rows without a Mission");
    require(contains(thrownLogic([&] { h.missionLastObjectiveText(); }), "NULL ScriptManager +0x3c Mission"),
            "missionLastObjectiveText without a Mission");
    o.missionObject = std::make_unique<RetailMission>(o.text);
    auto fields = o.missionObject->fields();
    o.text.lastObjectiveText = 0x3059;
    for (int state : {0, 3, 4, 5}) {
        fields.state = state;
        o.missionObject->setFields(fields);
        require(oracleResult("lastObjectiveText state=" + std::to_string(state)) ==
                    std::to_string(h.missionLastObjectiveText()),
                "missionLastObjectiveText state " + std::to_string(state));
    }
    // Mission::message 0x336345 (the original passes the id through; the native body sets the text and plays 224).
    h.missionMessage(0x3021);
    require(oracleRows("message mission=1 id=12321")[0] == "Mission::message mission 12321" &&
                o.text.currentMessage == 0x3021 && o.missionWorld.log == std::vector<std::string>{"playSound 224 loop=0"},
            "missionMessage reaches Mission::message");
    h.missionMessage(-1);
    require(oracleRows("message mission=1 id=-1")[0] == "Mission::message mission -1" && o.text.currentMessage == -1 &&
                o.missionWorld.log.size() == 1,
            "missionMessage(-1) clears without a sound");
    h.missionSkipFadeOut();
    require(oracleResult("skipFadeOut mission=1") == "+0xf1 " + std::to_string(o.missionObject->fields().skipFade),
            "missionSkipFadeOut");
    h.missionResumeFadeOut();
    require(oracleResult("resumeFadeOut mission=1") == "+0xf1 " + std::to_string(o.missionObject->fields().skipFade),
            "missionResumeFadeOut");
}

void worldRows() {
    WorldRig w;
    calls.clear();
    worldLookup(w);
    worldCharacters(w);
    worldSpeedAndVehicleTag(w);
    worldCheckpoints(w);
    worldPlayer(w);
    worldCameraMenuSound(w);
    worldWanted(w);
    worldMission(w);
    require(calls.empty(), "no world row reaches a part");
}
} // namespace

int main() {
    try {
        routing();
        worldRowsBoundary();
        worldRows();
        production();
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    std::cout << "world_host_script_facade: " << checks << " checks passed\n";
    return 0;
}
