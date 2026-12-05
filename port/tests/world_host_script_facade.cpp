// OG-270 (HOST_INVENTORY.md cluster K33): the production RetailScriptHost facade (world_host_script_facade.h).
//
// Table-driven routing: the facade template over six recording parts (one per K33..K38 part, each with exactly
// the methods the real part has, same names and signatures). Every RetailScriptHost row is called once with
// distinct arguments; the row must reach its one part exactly once with the same arguments, and the facade must
// return that part's result unchanged. The 33 strict rows must throw std::logic_error naming the method and its
// original before reaching any part; the K37 rows before bindFlow are a composition error.
// Production: RetailWorldScriptHost over the real K33 / K34 / K35 / K36 / K38 parts (owners that throw if
// touched): a NULL-handle row of each reaches that part's own NULL-dereference stop. The parts' behaviour is
// their own tests' (tests/world_host_script_*.cpp).
//
// The row lists below are generated from the RetailScriptHost declaration (retail_script_vm.h) and the part
// classes by port/build/reviews/OG-270/work/gen.py (rows / strictcalls).
#include "world_host_script_facade.h"

#include "world_host_spawn.h"

#include <array>
#include <cstdint>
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

void routing() {
    RecordingK33 k33;
    RecordingK34 k34;
    RecordingK35 k35;
    RecordingK36 k36;
    RecordingK37 k37;
    RecordingK38 k38;
    RecordingHost facade(k33, k34, k35, k36, k38);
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

// ---------------------------------------------------------------- strict rows
const std::vector<std::pair<const char *, void (*)(RetailScriptHost &)>> strictCalls = {
    {"player", [](RetailScriptHost &h) { h.player(); }},
    {"gameObjectByName", [](RetailScriptHost &h) { h.gameObjectByName(std::string("arg0"), false); }},
    {"objectCategory", [](RetailScriptHost &h) { h.objectCategory(RetailScriptObject{0x1000}); }},
    {"objectName", [](RetailScriptHost &h) { h.objectName(RetailScriptObject{0x1000}); }},
    {"speed", [](RetailScriptHost &h) { h.speed(RetailScriptObject{0x1000}); }},
    {"movementFlags", [](RetailScriptHost &h) { h.movementFlags(RetailScriptObject{0x1000}); }},
    {"walkToLocation",
     [](RetailScriptHost &h) { h.walkToLocation(RetailScriptObject{0x1000}, RetailScriptVec3{2.5f, 3.5f, 4.5f}); }},
    {"runToLocation",
     [](RetailScriptHost &h) { h.runToLocation(RetailScriptObject{0x1000}, RetailScriptVec3{2.5f, 3.5f, 4.5f}); }},
    {"npcFlags", [](RetailScriptHost &h) { h.npcFlags(RetailScriptObject{0x1000}); }},
    {"npcTagForKill", [](RetailScriptHost &h) { h.npcTagForKill(RetailScriptObject{0x1000}, false); }},
    {"vehicleTagForKill", [](RetailScriptHost &h) { h.vehicleTagForKill(RetailScriptObject{0x1000}, false); }},
    {"checkpointRadius", [](RetailScriptHost &h) { h.checkpointRadius(RetailScriptObject{0x1000}); }},
    {"checkpointMinimumWanted", [](RetailScriptHost &h) { h.checkpointMinimumWanted(RetailScriptObject{0x1000}); }},
    {"checkpointMaximumWanted", [](RetailScriptHost &h) { h.checkpointMaximumWanted(RetailScriptObject{0x1000}); }},
    {"checkpointStopsPlayer", [](RetailScriptHost &h) { h.checkpointStopsPlayer(RetailScriptObject{0x1000}); }},
    {"playerContext", [](RetailScriptHost &h) { h.playerContext(); }},
    {"setPlayerPendingVehicle", [](RetailScriptHost &h) { h.setPlayerPendingVehicle(RetailScriptObject{0x1000}); }},
    {"setPlayerCheckpointObject", [](RetailScriptHost &h) { h.setPlayerCheckpointObject(RetailScriptObject{0x1000}); }},
    {"setSceneCamera", [](RetailScriptHost &h) { h.setSceneCamera(RetailScriptObject{0x1000}); }},
    {"setTouchScreenInputs", [](RetailScriptHost &h) { h.setTouchScreenInputs(true); }},
    {"setTutorialIds", [](RetailScriptHost &h) { h.setTutorialIds(std::int32_t(-100), std::int32_t(-101)); }},
    {"setSoundUnknown140", [](RetailScriptHost &h) { h.setSoundUnknown140(true); }},
    {"setWantedLevel", [](RetailScriptHost &h) { h.setWantedLevel(std::int32_t(-100)); }},
    {"processWantedLevel", [](RetailScriptHost &h) { h.processWantedLevel(); }},
    {"storeWantedLevel", [](RetailScriptHost &h) { h.storeWantedLevel(); }},
    {"resetWantedLevel", [](RetailScriptHost &h) { h.resetWantedLevel(); }},
    {"lockWantedLevel", [](RetailScriptHost &h) { h.lockWantedLevel(std::int32_t(-100)); }},
    {"unlockWantedLevel", [](RetailScriptHost &h) { h.unlockWantedLevel(); }},
    {"restoreWantedLevel", [](RetailScriptHost &h) { h.restoreWantedLevel(); }},
    {"missionLastObjectiveText", [](RetailScriptHost &h) { h.missionLastObjectiveText(); }},
    {"missionMessage", [](RetailScriptHost &h) { h.missionMessage(std::int32_t(-100)); }},
    {"missionResumeFadeOut", [](RetailScriptHost &h) { h.missionResumeFadeOut(); }},
    {"missionSkipFadeOut", [](RetailScriptHost &h) { h.missionSkipFadeOut(); }},
};

void strictRows() {
    RecordingK33 k33;
    RecordingK34 k34;
    RecordingK35 k35;
    RecordingK36 k36;
    RecordingK37 k37;
    RecordingK38 k38;
    RecordingHost facade(k33, k34, k35, k36, k38);
    facade.bindFlow(k37);
    RetailScriptHost &host = facade;

    const auto &rows = RetailScriptHostStrictRows::rows();
    require(rows.size() == 33 && strictCalls.size() == rows.size(), "33 strict rows");
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const std::string method = rows[i].method;
        require(method == strictCalls[i].first, "strict row " + method + " in declaration order");
        require(!routedRows.count(method), method + " is not also a part row");
        require(contains(rows[i].original, "0x") || contains(rows[i].original, "+") ||
                    contains(rows[i].original, "s_type"),
                method + " names its original address / field");
        calls.clear();
        const auto message = thrownLogic([&] { strictCalls[i].second(host); });
        require(contains(message, "RetailScriptHost::" + method + ": ") && contains(message, rows[i].original) &&
                    contains(message, "no K33..K38 part owner"),
                method + " throws naming its original (got: " + message + ")");
        require(calls.empty(), method + " reaches no part");
    }
    require(routedRows.size() + rows.size() == 182, "149 part rows + 33 strict rows = the 182 RetailScriptHost rows");
}

// ---------------------------------------------------------------- production parts
// Owners that throw if a part reaches them: the NULL-handle rows below stop in the part before any owner call.
[[noreturn]] void untouched(const char *owner) {
    throw std::runtime_error(std::string("owner reached: ") + owner);
}
struct Objects final : RetailScriptObjectsOwners {
    RetailGameObjectManagerLists *gameObjectLists() override { untouched("s_gom"); }
    RetailActorAnimationGlobals &animation() override { untouched("s_timelineController"); }
    std::array<float, 3> cameraPosition() override { untouched("camera"); }
    RetailMiniMap *minimap() override { untouched("MiniMap"); }
    RetailLock &lock() override { untouched("Lock"); }
    std::int32_t lrand48() override { untouched("lrand48"); }
    RetailLevelObjectKindsGlobals &kindGlobals() override { untouched("RetailLevelObjectKindsGlobals"); }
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
    RetailWorldScriptObjects k33(objectOwners);
    RetailWorldScriptVehicles k34(RetailScriptVehicleOwners{[]() -> RetailGameObjectManagerLists * {
                                                                untouched("s_gom");
                                                            },
                                                            vehicleCallees, physicCallees});
    RetailWorldScriptNpcs k35(npcOwners);
    RetailWorldScriptPlayer k36(playerOwners);
    RetailWorldScriptUi k38(uiOwners);
    RetailWorldScriptHost facade(k33, k34, k35, k36, k38);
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
    require(contains(thrownLogic([&] { host.player(); }), "PlayerTest::GetPlayer 0x300dc9"),
            "production strict row player()");
}
} // namespace

int main() {
    try {
        routing();
        strictRows();
        production();
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    std::cout << "world_host_script_facade: " << checks << " checks passed\n";
    return 0;
}
