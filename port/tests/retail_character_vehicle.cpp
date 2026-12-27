// OG-350: the Character vehicle transitions (retail_character_vehicle.h) against original execution: every case
// of tests/retail_character_vehicle_original.inc (port/build/reviews/OG-350/og350_oracle.py, unicorn over the
// original ARM bodies) replays its inputs through a recording RetailCharacterVehicleTransition and compares the
// call / store trace and the final words row by row. OG-362 adds openVehicleDoorFromInside 0x2f4fa1 (the same
// recorder) and goToVehicle 0x2f2ed9 (a recording RetailCharacterVehicleApproach) from
// tests/retail_character_vehicle_og362_original.inc (port/build/reviews/OG-362/og362_oracle.py).
#include "../retail_character_vehicle.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section;
    const char *line;
};
const OracleLine oracle[] = {
#include "retail_character_vehicle_original.inc"
};
const OracleLine oracle362[] = {
#include "retail_character_vehicle_og362_original.inc"
};

void require(bool ok, const std::string &what) {
    if (!ok)
        throw std::runtime_error(what);
}

std::string hex(std::uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", v);
    return text;
}
std::uint32_t bits(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
float fromBits(std::uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
std::string hexes(const float *v, std::size_t n) {
    std::string out;
    for (std::size_t i = 0; i < n; ++i)
        out += (i ? " " : "") + hex(bits(v[i]));
    return out;
}
std::vector<float> floats(const std::string &text, std::size_t count) {
    std::istringstream in(text);
    std::vector<float> out;
    std::string word;
    while (in >> word)
        out.push_back(fromBits(static_cast<std::uint32_t>(std::stoul(word, nullptr, 16))));
    require(out.size() == count, "float count in '" + text + "'");
    return out;
}

using Object = RetailCharacterVehicleTransition::Object;
alignas(16) unsigned char identities[8][16];
Object identity(std::size_t i) { return reinterpret_cast<Object>(&identities[i][0]); }

struct Case {
    std::string fn;
    std::vector<bool> args;
    bool vehicle = false;
    std::string driver, player, target;
    std::array<bool, 2> closed{}, opened{};
    bool low = false, immobilized = false;
    std::uint32_t flags240 = 0, flags344 = 0;
    std::int32_t behavior = 0, category428 = 0, category = 0, specific = 0, rand = 0;
    bool mark = false;
    float entryScale = 0, doorScale = 0;
    RetailActorHeadingQuaternion rotation{};
    RetailSceneMatrix self{}, leftDoor{}, rightDoor{};
};

// The original endpoints of og350_oracle.py, each logging what the harness logs and answering the case's values.
struct Recorder final : RetailCharacterVehicleTransition {
    const Case &c;
    std::vector<std::string> log;
    std::map<Object, std::string> names;
    Object selfId = identity(0), driverId = nullptr, playerId = nullptr, vehicleId = identity(3),
           targetId = nullptr, targetDriverId = nullptr;
    bool seated = false;
    std::uint32_t flags240Word = 0, flags344Word = 0;
    std::uint8_t byte256 = 0x77, byte289 = 0, sound8c = 0;

    explicit Recorder(const Case &value) : c(value) {
        names[selfId] = "self";
        names[vehicleId] = "vehicle";
        if (c.driver == "self") {
            driverId = selfId;
        } else if (c.driver == "npc") {
            driverId = identity(1);
            names[driverId] = "driver";
        } else if (c.driver == "player") {
            driverId = identity(2);
            names[driverId] = "player";
            playerId = driverId;
        }
        if (c.player == "self") {
            playerId = selfId;
        } else if (c.player == "other" && !playerId) {
            playerId = identity(2);
            names[playerId] = "player";
        }
        if (c.target != "none") {
            targetId = identity(4);
            names[targetId] = "target";
            if (c.target == "vehicle+driver") {
                targetDriverId = identity(5);
                names[targetDriverId] = "target driver";
            }
        }
        seated = c.vehicle;
        flags240Word = c.flags240;
        flags344Word = c.flags344;
        byte289 = c.mark ? 1 : 0;
    }
    std::string who(Object o) const {
        const auto it = names.find(o);
        return it != names.end() ? it->second : (o ? "other" : "NULL");
    }
    void needVehicle(const char *row) const {
        if (!seated)
            throw RetailCharacterVehicleError(std::string(row) + " with Character +188 NULL");
    }

    Object self() override { return selfId; }
    std::uint32_t &flags240() override { return flags240Word; }
    void setExitPending(bool v) override { byte256 = v ? 1 : 0; }
    bool exitMark() override { return byte289 != 0; }
    void setExitMark() override { byte289 = 1; }
    void removeCollisions() override { log.push_back("Character::removeCollisions self"); }
    void resetCollisions() override { log.push_back("Character::resetCollisions self"); }
    void copyVehiclePhysicInfo() override {
        needVehicle("SetPhysicInfo");
        log.push_back("PhysicAttributes::SetPhysicInfo self PhysicAttributes vehicle PhysicInfo 0");
    }
    RetailSceneMatrix sceneAbsolute() override {
        log.push_back("self sceneNode getAbsoluteTransformation");
        return c.self;
    }
    void sceneSetRotation(const Quaternion &q) override {
        log.push_back("self sceneNode setRotation " + hexes(q.data(), 4));
    }
    Quaternion getRotation() override {
        log.push_back("self GetRotation");
        return c.rotation;
    }
    void setRotation(const Quaternion &q) override { log.push_back("self SetRotation " + hexes(q.data(), 4)); }
    void setBodyXForm(float x, float y, float angle) override {
        const float xy[2] = {x, y};
        log.push_back("b2Body::SetXForm self body " + hexes(xy, 2) + " angle " + hex(bits(angle)));
    }
    void setTargetToVehicle() override {
        needVehicle("SetTarget");
        log.push_back("self SetTarget vehicle");
    }
    void clearVehicle() override {
        log.push_back("self setVehicle NULL");
        seated = false;
    }
    std::int32_t specificAnimation(std::int32_t id) override {
        log.push_back("Character::getSpecificAnimation self " + std::to_string(id));
        return c.specific;
    }
    std::int32_t driverBehavior() override { return c.behavior; }
    std::int32_t category(Object o) override {
        if (o == selfId)
            return c.category;
        if (o && o == targetId)
            return c.target.rfind("vehicle", 0) == 0 ? 3 : 5;
        throw RetailCharacterVehicleError("s_type of an object the case has no category for: " + who(o));
    }
    std::int32_t category428() override { return c.category428; }
    Object target260() override { return targetId; }
    Object vehicleDriverOf(Object vehicle) override {
        require(vehicle == targetId, "vehicleDriverOf of the target only");
        return targetDriverId;
    }
    void removeAi() override { log.push_back("AIManager::removeAI self"); }
    void addAi(std::int32_t state) override { log.push_back("AIManager::addAI self " + std::to_string(state)); }
    void attackTarget(Object o) override { log.push_back("NPC::attackTarget self " + who(o)); }
    void raiseNpcEvent(std::int32_t state) override {
        log.push_back("EventManager::raise type 16 state " + std::to_string(state) + " self");
        log.push_back("EvNPC::~EvNPC");
    }
    bool setAnimation(Object o, std::int32_t id, float speed, bool loop, bool root, bool dir) override {
        log.push_back(who(o) + " setAnimation " + std::to_string(id) + " " + hex(bits(speed)) + " loop=" +
                      std::to_string(loop) + " root=" + std::to_string(root) + " dir=" + std::to_string(dir));
        return true;
    }
    bool isPlayer(Object o) override {
        log.push_back("Character::isPlayer " + who(o));
        return playerId ? o == playerId : o == nullptr;
    }
    Object player() override {
        log.push_back("PlayerTest::GetPlayer");
        return playerId;
    }
    void show(Object o) override { log.push_back("Character::show " + who(o)); }
    void positionInVehicle(Object o, bool left) override {
        log.push_back("Character::positionInVehicle " + who(o) + " " + std::to_string(left));
    }
    void stopDriving(Object o, std::int32_t state, bool left) override {
        require(o == driverId, "stopDriving of the driver");
        log.push_back("PlayerTest::stopDriving PlayerTest " + std::to_string(state) + " " + std::to_string(left));
    }
    void lockControls() override { log.push_back("CControlManager::lock controls"); }
    void unlockControls() override { log.push_back("CControlManager::unlock controls"); }
    std::int32_t lrand48() override {
        log.push_back("lrand48");
        return c.rand;
    }
    void playSound(std::int32_t id) override {
        sound8c = 1;
        log.push_back("SoundManager::playEx " + std::to_string(id) +
                      " bracket=1 00000000 00000000 3f800000 00000000 00000001 3f800000 00000000");
        sound8c = 0;
    }
    bool hasVehicle() override { return seated; }
    Object vehicleObject() override { return needVehicle("vehicleObject"), vehicleId; }
    bool isDoorClosed(bool left) override {
        needVehicle("Vehicle::isDoorClosed");
        log.push_back("Vehicle::isDoorClosed " + std::to_string(left));
        return c.closed[left ? 1 : 0];
    }
    bool isDoorOpened(bool left) override {
        needVehicle("Vehicle::isDoorOpened");
        log.push_back("Vehicle::isDoorOpened " + std::to_string(left));
        return c.opened[left ? 1 : 0];
    }
    void openDoor(bool left) override { log.push_back("Vehicle::openDoor " + std::to_string(left)); }
    void openDoorFromInside(bool left) override {
        log.push_back("Vehicle::openDoorFromInside " + std::to_string(left));
    }
    void closeDoor(bool left) override { log.push_back("Vehicle::closeDoor " + std::to_string(left)); }
    void immobilize() override { log.push_back("Vehicle::immobilize"); }
    void mobilize() override { log.push_back("Vehicle::mobilize"); }
    bool immobilized() override { return c.immobilized; }
    std::uint32_t &flags344() override { return needVehicle("flags344"), flags344Word; }
    Object driver() override { return needVehicle("Vehicle +696"), driverId; }
    void setDriver(Object o) override {
        log.push_back("Vehicle::setDriver " + who(o));
        driverId = o;
    }
    bool isLowVehicle() override {
        log.push_back("Vehicle::isLowVehicle");
        return c.low;
    }
    float entryAnimationScale() override { return c.entryScale; }
    float doorAnimationScale() override { return c.doorScale; }
    void hideHighlight() override { log.push_back("LevelObject::showHighlight vehicle -1"); }
    void stop() override { log.push_back("Vehicle Stop"); }
    RetailSceneMatrix doorAbsolute(bool left) override {
        needVehicle("door dummy");
        log.push_back(std::string("door ") + (left ? "left" : "right") + " getAbsoluteTransformation");
        return left ? c.leftDoor : c.rightDoor;
    }

    std::string words() const {
        char text[160];
        std::snprintf(text, sizeof text, "= flags240 %08x byte256 %02x byte289 %02x sound8c %02x flags344 %08x driver ",
                      flags240Word, byte256, byte289, sound8c, c.vehicle ? flags344Word : 0u);
        return std::string(text) + (c.vehicle ? who(driverId) : "-");
    }
};

Case parse(const std::string &name, const std::vector<std::string> &rows) {
    Case c;
    char fn[64], args[8], driver[16], player[16], target[24];
    int vehicle, c0, c1, o0, o1, low, immobilized;
    require(std::sscanf(rows.at(0).c_str(),
                        "in fn=%63s args=%7s vehicle=%d driver=%15s player=%15s closed=%1d%1d opened=%1d%1d low=%d "
                        "immobilized=%d",
                        fn, args, &vehicle, driver, player, &c0, &c1, &o0, &o1, &low, &immobilized) == 11 ||
                std::sscanf(rows.at(0).c_str(),
                            "in fn=%63s args= vehicle=%d driver=%15s player=%15s closed=%1d%1d opened=%1d%1d low=%d "
                            "immobilized=%d",
                            fn, &vehicle, driver, player, &c0, &c1, &o0, &o1, &low, &immobilized) == 10,
            name + ": the input row");
    c.fn = fn;
    if (rows[0].find("args= ") == std::string::npos)
        for (const char *p = args; *p; ++p)
            c.args.push_back(*p == '1');
    c.vehicle = vehicle != 0;
    c.driver = driver;
    c.player = player;
    c.closed = {c0 != 0, c1 != 0};
    c.opened = {o0 != 0, o1 != 0};
    c.low = low != 0;
    c.immobilized = immobilized != 0;
    unsigned f240, f344;
    int behavior, mark, cat428, cat, specific, rnd;
    require(std::sscanf(rows.at(1).c_str(),
                        "in words flags240=%x flags344=%x behavior=%d mark=%d category428=%d category=%d target=%23s "
                        "specific=%d rand=%d",
                        &f240, &f344, &behavior, &mark, &cat428, &cat, target, &specific, &rnd) == 9,
            name + ": the words row");
    c.flags240 = f240;
    c.flags344 = f344;
    c.behavior = behavior;
    c.mark = mark != 0;
    c.category428 = cat428;
    c.category = cat;
    c.target = target;
    c.specific = specific;
    c.rand = rnd;
    const auto take = [&](std::size_t row, const std::string &prefix, std::size_t count) {
        require(rows.at(row).rfind(prefix, 0) == 0, name + ": " + prefix);
        return floats(rows[row].substr(prefix.size()), count);
    };
    const auto scales = take(2, "in scales ", 2);
    c.entryScale = scales[0];
    c.doorScale = scales[1];
    const auto q = take(3, "in rotation ", 4);
    std::copy(q.begin(), q.end(), c.rotation.begin());
    const auto m0 = take(4, "in selfMatrix ", 16);
    std::copy(m0.begin(), m0.end(), c.self.begin());
    const auto m1 = take(5, "in leftDoorMatrix ", 16);
    std::copy(m1.begin(), m1.end(), c.leftDoor.begin());
    const auto m2 = take(6, "in rightDoorMatrix ", 16);
    std::copy(m2.begin(), m2.end(), c.rightDoor.begin());
    return c;
}

void run(Recorder &r, const Case &c) {
    const auto arg = [&](std::size_t i) { return c.args.at(i); };
    if (c.fn == "enterVehicle")
        retailCharacterEnterVehicle(r, arg(0), arg(1), arg(2));
    else if (c.fn == "getOutOfVehicle")
        retailCharacterGetOutOfVehicle(r, arg(0), arg(1));
    else if (c.fn == "getInVehicle")
        retailCharacterGetInVehicle(r, arg(0));
    else if (c.fn == "exitVehicle")
        retailCharacterExitVehicle(r, arg(0));
    else if (c.fn == "closeVehicleDoorFromInside")
        retailCharacterCloseVehicleDoorFromInside(r, arg(0));
    else if (c.fn == "throwOutDriver")
        retailCharacterThrowOutDriver(r, arg(0));
    else if (c.fn == "hijacked")
        retailCharacterHijacked(r);
    else if (c.fn == "positionAtDoor")
        retailCharacterPositionAtDoor(r, arg(0));
    else if (c.fn == "openVehicleDoor")
        retailCharacterOpenVehicleDoor(r, arg(0));
    else if (c.fn == "ejectFromVehicle")
        retailCharacterEjectFromVehicle(r, arg(0));
    else if (c.fn == "openVehicleDoorFromInside")
        retailCharacterOpenVehicleDoorFromInside(r, arg(0)); // OG-362
    else
        throw std::runtime_error("unknown function " + c.fn);
}

void compare(const std::string &name, const std::vector<std::string> &expected, const std::vector<std::string> &log) {
    if (expected == log)
        return;
    std::string text = "mismatch: " + name + "\n  original:\n";
    for (const auto &l : expected)
        text += "    " + l + "\n";
    text += "  port:\n";
    for (const auto &l : log)
        text += "    " + l + "\n";
    throw std::runtime_error(text);
}

// OG-362: the og362_oracle.py goToVehicle endpoints (self vt+0xb8 / +0xd0 / +0xd4, door vt+0xb8, Vehicle
// vt+0x38), each logging what the harness logs; setVehicle stores +188 like PlayerTest::setVehicle.
struct ApproachRecorder final : RetailCharacterVehicleApproach {
    Point leftDoor{}, rightDoor{}, right{};
    bool setVehicleStores = true, seated = false;
    std::vector<std::string> log;

    void needVehicle(const char *row) const {
        if (!seated)
            throw RetailCharacterVehicleError(std::string(row) + " with Character +188 NULL");
    }
    void setVehicle() override {
        log.push_back("self setVehicle vehicle");
        seated = setVehicleStores;
    }
    Point doorAbsolutePosition(bool left) override {
        needVehicle("door vt+0xb8");
        log.push_back(std::string("door ") + (left ? "left" : "right") + " getAbsolutePosition");
        return left ? leftDoor : rightDoor;
    }
    Point vehicleRight() override {
        needVehicle("Vehicle vt+0x38");
        log.push_back("vehicle GetRight");
        return right;
    }
    void walkToLocation(const Point &p) override { log.push_back("self walkToLocation " + hexes(p.data(), 3)); }
    void runToLocation(const Point &p) override { log.push_back("self runToLocation " + hexes(p.data(), 3)); }
};

std::map<std::string, std::size_t> replay(const OracleLine *begin, const OracleLine *end, std::size_t &count) {
    std::map<std::string, std::vector<std::string>> cases;
    std::vector<std::string> order;
    for (auto *l = begin; l != end; ++l) {
        if (!cases.count(l->section))
            order.emplace_back(l->section);
        cases[l->section].emplace_back(l->line);
    }
    std::map<std::string, std::size_t> perFunction;
    for (const auto &name : order) {
        const auto &rows = cases[name];
        if (rows.at(0).rfind("in fn=goToVehicle ", 0) == 0) {
            const std::string prefix = "in fn=goToVehicle args=";
            const auto args = rows[0].substr(prefix.size());
            require(args.size() == 4, name + ": the goToVehicle args");
            ApproachRecorder r;
            const auto point = [&](std::size_t row, const std::string &key) {
                require(rows.at(row).rfind("in " + key + " ", 0) == 0, name + ": " + key);
                const auto v = floats(rows[row].substr(key.size() + 4), 3);
                return RetailCharacterVehicleApproach::Point{v[0], v[1], v[2]};
            };
            r.leftDoor = point(1, "leftDoor");
            r.rightDoor = point(2, "rightDoor");
            r.right = point(3, "right");
            retailCharacterGoToVehicle(r, args[0] == '1', args[1] == '1', args[2] == '1', args[3] == '1');
            r.log.push_back(std::string("= vehicle188 ") + (r.seated ? "vehicle" : "NULL"));
            compare(name, std::vector<std::string>(rows.begin() + 4, rows.end()), r.log);
            ++perFunction["goToVehicle"];
            continue;
        }
        const Case c = parse(name, rows);
        Recorder r(c);
        run(r, c);
        r.log.push_back(r.words());
        compare(name, std::vector<std::string>(rows.begin() + 7, rows.end()), r.log);
        ++perFunction[c.fn];
    }
    count = order.size();
    return perFunction;
}

void oracleCases() {
    std::size_t count = 0;
    const auto perFunction = replay(std::begin(oracle), std::end(oracle), count);
    require(perFunction.size() == 10, "all ten transitions covered");
    for (const auto &[fn, n] : perFunction)
        std::cout << "  " << fn << ": " << n << " original cases\n";
    std::cout << "Character vehicle transitions: " << count << " original cases\n";
    // OG-362: openVehicleDoorFromInside 0x2f4fa1 and goToVehicle 0x2f2ed9.
    const auto og362 = replay(std::begin(oracle362), std::end(oracle362), count);
    require(og362.size() == 2 && og362.count("openVehicleDoorFromInside") && og362.count("goToVehicle"),
            "openVehicleDoorFromInside and goToVehicle covered");
    for (const auto &[fn, n] : og362)
        std::cout << "  " << fn << ": " << n << " original cases\n";
    std::cout << "OG-362 transitions: " << count << " original cases\n";
}

// OG-746: the driver who gets out. No getOutOfVehicle row above has the Character himself at +696, where both arms end with
// the compare (0x2f4f4c, 0x2f4f8c) that calls Vehicle::setDriver(NULL) 0x2f4f92 last; another driver stays.
void driverGetsOut() {
    for (const bool left : {true, false}) {
        const auto ran = [&](const char *driver) {
            Case c;
            c.fn = "getOutOfVehicle";
            c.args = {left, false};
            c.vehicle = true;
            c.driver = driver;
            c.target = "none";
            Recorder r(c);
            run(r, c);
            return std::make_pair(r.log, r.driverId == nullptr);
        };
        auto other = ran("npc");
        const auto himself = ran("self");
        require(!other.second && himself.second, "OG-746: getOutOfVehicle clears +696 of the driver himself only");
        other.first.push_back("Vehicle::setDriver NULL");
        require(himself.first == other.first, "OG-746: Vehicle::setDriver(NULL) is getOutOfVehicle's last call");
    }
}

// The original NULL dereferences reach the interface rows, which throw (no silent default).
void nullBoundaries() {
    Case c;
    c.fn = "enterVehicle";
    c.vehicle = false;
    c.target = "none";
    Recorder r(c);
    bool threw = false;
    try {
        retailCharacterEnterVehicle(r, true, true, false); // isDoorClosed of +188 NULL
    } catch (const RetailCharacterVehicleError &) {
        threw = true;
    }
    require(threw, "enterVehicle with +188 NULL dereferences it (throws)");
    // exitVehicle's +289 arm with a NULL +260 target dereferences it.
    c.fn = "exitVehicle";
    c.category = 5;
    c.category428 = 1;
    c.mark = true;
    Recorder e(c);
    threw = false;
    try {
        retailCharacterExitVehicle(e, true);
    } catch (const RetailCharacterVehicleError &) {
        threw = true;
    }
    require(threw, "exitVehicle's +289 arm with a NULL +260 target throws at its s_type read");
    // OG-362: openVehicleDoorFromInside has no +188 test; positionInVehicle and show run, then isDoorClosed
    // dereferences the NULL +188.
    c.fn = "openVehicleDoorFromInside";
    Recorder o(c);
    threw = false;
    try {
        retailCharacterOpenVehicleDoorFromInside(o, true);
    } catch (const RetailCharacterVehicleError &) {
        threw = true;
    }
    require(threw && o.log == std::vector<std::string>{"Character::positionInVehicle self 1", "Character::show self"},
            "openVehicleDoorFromInside with +188 NULL throws at Vehicle::isDoorClosed after positionInVehicle / show");
    // goToVehicle(NULL): setVehicle leaves +188 NULL, and the door read dereferences it.
    ApproachRecorder g;
    g.setVehicleStores = false;
    threw = false;
    try {
        retailCharacterGoToVehicle(g, false, true, false, false);
    } catch (const RetailCharacterVehicleError &) {
        threw = true;
    }
    require(threw && g.log == std::vector<std::string>{"self setVehicle vehicle"},
            "goToVehicle with +188 NULL after setVehicle throws at the door read");
    std::cout << "NULL boundaries: enterVehicle +188, exitVehicle +260, openVehicleDoorFromInside +188, "
                 "goToVehicle +188\n";
}

// The twelve Vehicle animation selectors (llvm-objdump --mcpu=arm1136jf-s 0x308f35..0x30903f: each calls
// isLowVehicle 0x308ef1 once, then `movs r0, #low` / `movs r0, #high`; the eject pair ignores the result).
// The ten transitions reach only some of them (getRightThrown / getRightThrow are not called by any), so the
// oracle trace alone does not pin every constant.
void selectors() {
    using Selector = std::int32_t (*)(RetailCharacterVehicleTransition &);
    struct Row {
        const char *name;
        Selector fn;
        std::int32_t low, high;
    };
    const Row rows[] = {
        {"getRightThrownAnimation 0x308f35", retailVehicleRightThrownAnimation, 33, 31},
        {"getLeftThrownAnimation 0x308f4d", retailVehicleLeftThrownAnimation, 32, 30},
        {"getRightThrowAnimation 0x308f65", retailVehicleRightThrowAnimation, 29, 27},
        {"getLeftThrowAnimation 0x308f7d", retailVehicleLeftThrowAnimation, 28, 26},
        {"getRightEjectAnimation 0x308f95", retailVehicleRightEjectAnimation, 8, 8},
        {"getLeftEjectAnimation 0x308fa5", retailVehicleLeftEjectAnimation, 7, 7},
        {"getRightExitAnimation 0x308fb5", retailVehicleRightExitAnimation, 16, 14},
        {"getLeftExitAnimation 0x308fcd", retailVehicleLeftExitAnimation, 15, 13},
        {"getRightCloseDoorFromInsideAnimation 0x308fe5", retailVehicleRightCloseDoorFromInsideAnimation, 4, 2},
        {"getLeftCloseDoorFromInsideAnimation 0x308ffd", retailVehicleLeftCloseDoorFromInsideAnimation, 3, 1},
        {"getRightEnterAnimation 0x309015", retailVehicleRightEnterAnimation, 12, 10},
        {"getLeftEnterAnimation 0x30902d", retailVehicleLeftEnterAnimation, 11, 9},
    };
    for (const auto &row : rows)
        for (const bool low : {true, false}) {
            Case c;
            c.low = low;
            Recorder r(c);
            const auto id = row.fn(r);
            require(id == (low ? row.low : row.high), std::string(row.name) + (low ? " low" : " high"));
            require(r.log.size() == 1 && r.log[0] == "Vehicle::isLowVehicle",
                    std::string(row.name) + ": one isLowVehicle");
        }
    std::cout << "Vehicle animation selectors: 12 x low / high\n";
}
} // namespace

int main() {
    try {
        oracleCases();
        driverGetsOut();
        nullBoundaries();
        selectors();
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "retail_character_vehicle: OK\n";
    return 0;
}
