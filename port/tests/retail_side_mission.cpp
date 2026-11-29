// OG-120 side-mission tests. The cases in retail_side_mission_cases.h were produced by executing
// the original ARM SideMission, TaxiSideMission, AmbulanceSideMission, DeliverySideMission,
// SideMissionManager, GSSideMissionMenu (ctor/update/dtor) and MissionConditionDriveWell code of
// the retail libsanangeles.so under unicorn (port/build/reviews/OG-120/tools/og120_oracle.py and
// og120_cases.py): only those functions execute, every other callee is a recording endpoint. Each
// callee is a numeric token; the recording host below emits the same tokens and models the same
// world doubles (level checkpoints, spawned checkpoints and NPCs, the player vehicle, return queues).
#include "retail_side_mission.h"
#include "retail_side_mission_cases.h"

#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

using Token = std::vector<int64_t>;
using Tokens = std::vector<Token>;

std::string show(const Tokens& tokens)
{
    std::ostringstream out;
    for (const auto& t : tokens) {
        out << '[';
        for (size_t i = 0; i < t.size(); ++i) out << (i ? "," : "") << t[i];
        out << ']';
    }
    return out.str();
}

int32_t floatBits(float value)
{
    int32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

float bitsFloat(int64_t bits)
{
    const int32_t word = static_cast<int32_t>(bits);
    float value;
    std::memcpy(&value, &word, sizeof value);
    return value;
}

// A cursor over the flat fixture vectors.
struct Reader {
    const std::vector<int64_t>& data;
    size_t at = 0;
    int64_t next()
    {
        require(at < data.size(), "fixture underflow");
        return data[at++];
    }
    bool done() const { return at == data.size(); }
};

// Return queues of og119/og120 Oracle.q: [default, v1, v2, ...]; each call returns the next v and
// then the default; a code without a queue returns 0.
struct Queues {
    std::map<int64_t, std::vector<int64_t>> values;
    int64_t take(int64_t code)
    {
        auto it = values.find(code);
        if (it == values.end() || it->second.empty()) return 0;
        auto& list = it->second;
        if (list.size() > 1) {
            const int64_t value = list[1];
            list.erase(list.begin() + 1);
            return value;
        }
        return list[0];
    }
};

struct Object {
    enum class Type { vehicle, checkpoint, npc } type;
    int32_t metatype = 0;
    int32_t objectType = 6;
    int32_t radius = 0;
    RetailSideMissionVector position{};
    uint32_t flags = 0;
    int32_t animation = -1;
    bool immobilized = false;
};

class Recorder final : public RetailSideMissionHost, public RetailDriveWellHost {
public:
    Tokens tokens;
    std::map<RetailSideMissionObject, Object> objects;
    std::vector<RetailSideMissionObject> vehicles, level;
    std::vector<RetailSideMissionVector> destinations{{0, 0, 0}};
    std::vector<int32_t> newRadius{500};
    Queues queues;
    RetailSideMissionObject vehicle = 0;
    RetailSideMissionVector carPosition{0, 0, 0};
    RetailSideMissionObject nextCheckpoint = 50, nextNpc = 100;
    // DriveWell vehicle fields (Vehicle +511, +506..509, +648) and WantedLevelManager +8.
    uint8_t flags511 = 0;
    std::array<bool, 4> contacts{};
    float skid = 0.0f;
    int32_t wanted = 0;

    void T(Token token) { tokens.push_back(std::move(token)); }
    static Token text(Token head, const std::string& value)
    {
        head.push_back(static_cast<int64_t>(value.size()));
        for (const char c : value) head.push_back(static_cast<unsigned char>(c));
        return head;
    }
    Object& object(RetailSideMissionObject id)
    {
        const auto it = objects.find(id);
        require(it != objects.end(), "unknown object " + std::to_string(id));
        return it->second;
    }
    template <class T> static T popFront(std::vector<T>& list)
    {
        if (list.size() > 1) {
            T value = list.front();
            list.erase(list.begin());
            return value;
        }
        return list.front();
    }
    void vec(Token& token, const RetailSideMissionVector& v)
    {
        for (const float x : v) token.push_back(floatBits(x));
    }

    // ---- RetailSideMissionHost ----
    void freezeRunningScripts() override { T({1, 0, -1}); }
    void unlockFrozenScripts() override { T({2}); }
    void displayOnMinimap(RetailSideMissionObject o, bool visible, bool animate) override
    {
        T({3, static_cast<int64_t>(o), visible, animate});
    }
    int32_t missionState() override
    {
        T({45});
        return static_cast<int32_t>(queues.take(45));
    }
    void pauseScripts() override { T({61}); }
    void resumeScripts() override { T({73}); }
    void message172(int32_t id, int32_t duration, int32_t slot) override { T({4, id, duration, slot}); }
    void message176(int32_t id, int32_t duration, int32_t slot) override { T({5, id, duration, slot}); }
    void message176Text(const std::string& value, int32_t duration) override { T(text({6, duration}, value)); }
    std::string getString(int32_t id) override
    {
        T({47, id});
        return "G" + std::to_string(id);
    }
    void setMenuText(int32_t slot, const std::optional<std::string>& value) override
    {
        if (value)
            T(text({7, slot}, *value));
        else
            T({7, slot, -1});
    }
    bool menuText(int32_t slot) override
    {
        T({8, slot});
        return queues.take(8) != 0;
    }
    void toggleRadio(bool on) override { T({9, on}); }
    void playSound(int32_t sound) override { T({10, sound}); }
    void clearTouchScreen() override { T({60}); }
    void hideHud() override { T({62}); }
    void showHud() override { T({72}); }
    int32_t menuDepth() override
    {
        T({63});
        return static_cast<int32_t>(queues.take(63));
    }
    void hideMenuTexts() override { T({64}); }
    void showMenuTexts() override { T({71}); }
    void setConfirmMessage(int32_t id) override
    {
        T({65});
        T({66, id});
    }
    void pushConfirm() override { T({67, 0}); }
    bool confirmed() override
    {
        T({65});
        T({69});
        return queues.take(69) != 0;
    }
    void pushFade() override { T({38}); }
    void pushSideMissionMenu() override { T({39}); }
    void popState() override { T({70}); }
    int32_t lrand48() override
    {
        T({46});
        return static_cast<int32_t>(queues.take(46));
    }
    RetailSideMissionObject playerVehicle() override { return vehicle; }
    RetailSideMissionVector position(RetailSideMissionObject o) override
    {
        T({12, static_cast<int64_t>(o)});
        auto& obj = object(o);
        return obj.type == Object::Type::vehicle ? carPosition : obj.position;
    }
    int32_t metatype(RetailSideMissionObject o) override
    {
        T({13, static_cast<int64_t>(o)});
        return object(o).metatype;
    }
    bool immobilized(RetailSideMissionObject v) override { return object(v).immobilized; }
    void immobilize(RetailSideMissionObject v) override
    {
        T({36, static_cast<int64_t>(v)});
        object(v).immobilized = true;
    }
    void mobilize(RetailSideMissionObject v) override
    {
        T({37, static_cast<int64_t>(v)});
        object(v).immobilized = false;
    }
    void stopVehicle(RetailSideMissionObject v) override { T({68, static_cast<int64_t>(v)}); }
    void addCash(int32_t amount, int32_t duration) override { T({40, amount, duration}); }
    void recordMissionCash(int32_t amount) override { T({41, amount}); }
    void recordTaxiSideMission() override { T({42}); }
    void recordDeliverySideMission() override { T({43}); }
    void recordAmbulanceSideMission() override { T({44}); }
    std::vector<RetailSideMissionObject> gameObjects(int32_t list) override
    {
        T({48, list});
        return level;
    }
    int32_t objectType(RetailSideMissionObject o) override { return object(o).objectType; }
    RetailSideMissionObject createGameObject(int32_t meta) override
    {
        T({15, meta});
        const RetailSideMissionObject id = nextCheckpoint++;
        Object cp{Object::Type::checkpoint};
        cp.metatype = meta;
        cp.radius = popFront(newRadius);
        objects[id] = cp;
        return id;
    }
    RetailSideMissionVector randomDestination(uint16_t material, uint16_t& surface, const RetailSideMissionVector& origin,
                                              float minimum, float maximum) override
    {
        Token t{14, material};
        vec(t, origin);
        t.push_back(floatBits(minimum));
        t.push_back(floatBits(maximum));
        T(t);
        surface = 7;
        return popFront(destinations);
    }
    void setPosition(RetailSideMissionObject o, const RetailSideMissionVector& p) override
    {
        Token t{16, static_cast<int64_t>(o)};
        vec(t, p);
        T(t);
        object(o).position = p;
    }
    void enable(RetailSideMissionObject o) override { T({17, static_cast<int64_t>(o)}); }
    void disable(RetailSideMissionObject o) override { T({18, static_cast<int64_t>(o)}); }
    int32_t checkpointRadius(RetailSideMissionObject o) override { return object(o).radius; }
    void removeAndDestroy(RetailSideMissionObject o) override { T({19, static_cast<int64_t>(o)}); }
    void removeObject(RetailSideMissionObject o) override { T({20, static_cast<int64_t>(o)}); }
    void addObject(RetailSideMissionObject o, int32_t list) override { T({21, static_cast<int64_t>(o), list}); }
    RetailSideMissionObject spawnNpc(int32_t meta, int32_t behavior, const RetailSideMissionVector& p, uint16_t region,
                                     uint16_t surface) override
    {
        Token t{22, meta, behavior};
        vec(t, p);
        t.push_back(region);
        t.push_back(surface);
        T(t);
        const RetailSideMissionObject id = nextNpc++;
        Object npc{Object::Type::npc};
        npc.flags = 0x80;
        objects[id] = npc;
        return id;
    }
    uint32_t objectFlags(RetailSideMissionObject o) override { return object(o).flags; }
    void setObjectFlags(RetailSideMissionObject o, uint32_t value) override { object(o).flags = value; }
    void setAnimation(RetailSideMissionObject npc, int32_t animation, float speed, bool loop, bool a, bool b) override
    {
        T({23, static_cast<int64_t>(npc), animation, floatBits(speed), loop, a, b});
        object(npc).animation = animation;
    }
    bool isCurrentAnimation(RetailSideMissionObject npc, int32_t animation) override
    {
        T({24, static_cast<int64_t>(npc), animation});
        return object(npc).animation == animation;
    }
    void die(RetailSideMissionObject npc, bool flag) override { T({25, static_cast<int64_t>(npc), flag}); }
    void goToIdle(RetailSideMissionObject npc) override { T({26, static_cast<int64_t>(npc)}); }
    void removeAi(RetailSideMissionObject npc) override { T({27, static_cast<int64_t>(npc)}); }
    void addAi(RetailSideMissionObject npc, int32_t state) override { T({28, static_cast<int64_t>(npc), state}); }
    void turnToward(RetailSideMissionObject npc, const RetailSideMissionVector& p) override
    {
        Token t{29, static_cast<int64_t>(npc)};
        vec(t, p);
        T(t);
    }
    void show(RetailSideMissionObject npc) override { T({30, static_cast<int64_t>(npc)}); }
    void hide(RetailSideMissionObject npc) override { T({31, static_cast<int64_t>(npc)}); }
    void resetCollisions(RetailSideMissionObject npc) override { T({32, static_cast<int64_t>(npc)}); }
    void removeCollisions(RetailSideMissionObject npc) override { T({33, static_cast<int64_t>(npc)}); }
    void goToVehicle(RetailSideMissionObject npc, RetailSideMissionObject v, bool a, bool b, bool c, bool d) override
    {
        T({34, static_cast<int64_t>(npc), static_cast<int64_t>(v), a, b, c, d});
    }
    void getOutOfVehicle(RetailSideMissionObject npc, bool a, bool b) override
    {
        T({35, static_cast<int64_t>(npc), a, b});
    }

    // ---- RetailDriveWellHost (vehicle id 200) ----
    int32_t vehicleHealth() override
    {
        T({50, 200});
        return static_cast<int32_t>(queues.take(50));
    }
    uint8_t vehicleFlags511() override { return flags511; }
    void setVehicleFlags511(uint8_t value) override { flags511 = value; }
    float vehicleSpeed() override
    {
        T({51, 200});
        return bitsFloat(queues.take(51));
    }
    std::array<bool, 4> wheelContacts() override { return contacts; }
    float skidAmount() override { return skid; }
    int32_t wantedLevel() override { return wanted; }
    void showSpyGauge(bool value) override { T({53, value}); }
    void useDriveWellBackground() override { T({54}); }
    void useSpyBackground() override { T({55}); }
    void setSpyGauge(float percentage) override { T({56, floatBits(percentage)}); }
    void log(int32_t kind, double value) override { T({52, kind, floatBits(static_cast<float>(value))}); }
};

Tokens expectedStep(Reader& events)
{
    Tokens out;
    const int64_t count = events.next();
    for (int64_t i = 0; i < count; ++i) {
        const int64_t length = events.next();
        Token t;
        for (int64_t k = 0; k < length; ++k) t.push_back(events.next());
        out.push_back(t);
    }
    return out;
}

std::vector<int64_t> missionFields(const RetailSideMission* mission, Recorder& host)
{
    std::vector<int64_t> out;
    if (!mission) return std::vector<int64_t>(17, 0);
    const auto f = mission->fields();
    out = {f.activeState, f.difficulty, f.timer, floatBits(f.reward), f.stopReason, static_cast<int64_t>(f.passenger),
           f.passenger ? static_cast<int64_t>(host.object(f.passenger).flags) : 0};
    if (const auto* taxi = dynamic_cast<const RetailTaxiSideMission*>(mission)) {
        out.push_back(static_cast<int64_t>(taxi->currentCheckpoint()));
        out.push_back(taxi->boardingDelay());
    } else if (const auto* ambulance = dynamic_cast<const RetailAmbulanceSideMission*>(mission)) {
        out.push_back(static_cast<int64_t>(ambulance->currentCheckpoint()));
        out.push_back(static_cast<int64_t>(ambulance->hospitals().size()));
        for (const auto id : ambulance->hospitals()) out.push_back(static_cast<int64_t>(id));
    } else if (const auto* delivery = dynamic_cast<const RetailDeliverySideMission*>(mission)) {
        out.push_back(static_cast<int64_t>(delivery->shops().size()));
        for (const auto id : delivery->shops()) out.push_back(static_cast<int64_t>(id));
        out.push_back(static_cast<int64_t>(delivery->currentCheckpoint()));
    }
    out.resize(17, 0);
    return out;
}

void configure(Recorder& host, const SideCase& c)
{
    Reader config{c.config};
    const int64_t nVehicles = config.next();
    for (int64_t i = 0; i < nVehicles; ++i) {
        Object v{Object::Type::vehicle};
        v.metatype = static_cast<int32_t>(config.next());
        host.objects[200 + i] = v;
        host.vehicles.push_back(200 + i);
    }
    const int64_t nLevel = config.next();
    for (int64_t i = 0; i < nLevel; ++i) {
        const auto id = static_cast<RetailSideMissionObject>(config.next());
        Object cp{Object::Type::checkpoint};
        cp.metatype = static_cast<int32_t>(config.next());
        for (auto& x : cp.position) x = static_cast<float>(config.next());
        cp.radius = static_cast<int32_t>(config.next());
        cp.objectType = static_cast<int32_t>(config.next());
        host.objects[id] = cp;
        host.level.push_back(id);
    }
    host.destinations.clear();
    const int64_t nDest = config.next();
    for (int64_t i = 0; i < nDest; ++i) {
        RetailSideMissionVector d;
        for (auto& x : d) x = bitsFloat(config.next());
        host.destinations.push_back(d);
    }
    host.newRadius.clear();
    const int64_t nRadius = config.next();
    for (int64_t i = 0; i < nRadius; ++i) host.newRadius.push_back(static_cast<int32_t>(config.next()));
    const int64_t nReturns = config.next();
    for (int64_t i = 0; i < nReturns; ++i) {
        const int64_t code = config.next();
        const int64_t n = config.next();
        auto& list = host.queues.values[code];
        for (int64_t k = 0; k < n; ++k) list.push_back(config.next());
    }
    require(config.done(), "config tail");
}

void testSideMissionCases(size_t& steps, size_t& tokenCount)
{
    for (const auto& c : sideMissionCases()) {
        Recorder host;
        configure(host, c);
        RetailSideMissionManager manager;
        RetailSideMissionMenu menu;
        Reader ops{c.ops}, events{c.events}, fields{c.fields};
        const int64_t width = fields.next();
        size_t index = 0;
        while (!ops.done()) {
            const int64_t length = ops.next();
            std::vector<int64_t> op;
            for (int64_t i = 0; i < length; ++i) op.push_back(ops.next());
            host.tokens.clear();
            switch (op[0]) {
            case 0: manager.init(host); break;
            case 1: manager.update(host, static_cast<uint32_t>(op[1])); break;
            case 2: manager.start(host); break;
            case 3: manager.stop(host, op[1] != 0); break;
            case 4: manager.draw(host); break;
            case 5: menu.ctor(host, manager); break;
            case 6: menu.update(host, manager); break;
            case 7: menu.dtor(host); break;
            case 8: host.vehicle = op[1] < 0 ? 0 : host.vehicles[static_cast<size_t>(op[1])]; break;
            case 9:
                for (int k = 0; k < 3; ++k) host.carPosition[k] = static_cast<float>(op[1 + k]);
                break;
            case 10: manager.confirm(); break;
            case 11: host.object(host.vehicle).immobilized = op[1] != 0; break;
            default: throw std::runtime_error("unknown op");
            }
            const Tokens expected = expectedStep(events);
            const std::string where = std::string(c.name) + " step " + std::to_string(index);
            require(host.tokens == expected, where + " tokens\n  native   " + show(host.tokens) + "\n  original " + show(expected));
            std::vector<int64_t> actual = {manager.currentStep(), manager.nextMissionTimer(),
                manager.currentMission() ? static_cast<int64_t>(manager.currentMission()->kind()) : -1};
            const RetailSideMission* missions[] = {manager.taxi(), manager.ambulance(), manager.delivery()};
            for (const auto* m : missions) {
                const auto f = missionFields(m, host);
                actual.insert(actual.end(), f.begin(), f.end());
            }
            actual.push_back(menu.unknown16);
            actual.push_back(static_cast<int64_t>(menu.stoppedVehicle));
            std::vector<int64_t> want;
            for (int64_t i = 0; i < width; ++i) want.push_back(fields.next());
            require(actual == want, where + " fields\n  native   " + show({actual}) + "\n  original " + show({want}));
            tokenCount += expected.size();
            ++steps;
            ++index;
        }
        require(events.done() && fields.done(), std::string(c.name) + " fixture tail");
    }
}

void testDriveWellCases(size_t& steps, size_t& tokenCount)
{
    for (const auto& c : driveWellCases()) {
        Recorder host;
        host.wanted = static_cast<int32_t>(c.config.at(0));
        std::optional<RetailMissionConditionDriveWell> condition;
        Reader ops{c.ops}, events{c.events}, fields{c.fields};
        const int64_t width = fields.next();
        size_t index = 0;
        while (!ops.done()) {
            const int64_t length = ops.next();
            std::vector<int64_t> op;
            for (int64_t i = 0; i < length; ++i) op.push_back(ops.next());
            host.tokens.clear();
            switch (op[0]) {
            case 0: condition.emplace(host); break;
            case 1: {
                const bool passes = condition->evaluate(host, static_cast<int32_t>(op[1]));
                host.T({99, passes});
                break;
            }
            case 2: condition->destroy(host); break;
            case 3:
                host.queues.values[50] = {op[1]};
                host.flags511 = static_cast<uint8_t>(op[2]);
                host.queues.values[51] = {op[3]};
                for (int i = 0; i < 4; ++i) host.contacts[i] = ((op[4] >> i) & 1) != 0;
                host.skid = bitsFloat(op[5]);
                break;
            case 4: host.wanted = static_cast<int32_t>(op[1]); break;
            default: throw std::runtime_error("unknown drive-well op");
            }
            const Tokens expected = expectedStep(events);
            const std::string where = std::string(c.name) + " step " + std::to_string(index);
            require(host.tokens == expected, where + " tokens\n  native   " + show(host.tokens) + "\n  original " + show(expected));
            std::vector<int64_t> actual(7, 0);
            if (condition) {
                const auto f = condition->fields();
                actual = {f.vehicleHealth, f.wantedLevel, floatBits(f.remainingScore), floatBits(f.speedPenalty),
                          floatBits(f.jumpPenalty), floatBits(f.driftPenalty), floatBits(f.wantedOvertimePenalty)};
            }
            actual.push_back(host.flags511);
            std::vector<int64_t> want;
            for (int64_t i = 0; i < width; ++i) want.push_back(fields.next());
            // Before the constructor runs the original object is zero memory; compare the vehicle flag only.
            if (!condition) {
                actual.assign(want.begin(), want.end() - 1);
                actual.push_back(host.flags511);
            }
            require(actual == want, where + " fields\n  native   " + show({actual}) + "\n  original " + show({want}));
            tokenCount += expected.size();
            ++steps;
            ++index;
        }
        require(events.done() && fields.done(), std::string(c.name) + " fixture tail");
    }
}

// Helpers outside the scenario streams: the static arithmetic and the original's unchecked reads.
void testHelpers()
{
    float minimum = 0, maximum = 0;
    RetailSideMission::getRange(minimum, maximum, 1, 300, 400, 600, 700);
    require(minimum == 33000.0f && maximum == 43000.0f, "getRange level 1");
    RetailSideMission::getRange(minimum, maximum, 10, 300, 400, 600, 700);
    require(minimum == 60000.0f && maximum == 70000.0f, "getRange level 10");
    // calculateTime floors at 30 s; 150 s/km at level 1 over 1 km is 146 s.
    require(RetailSideMission::calculateTime({0, 0, 0}, {100, 0, 0}, 150, 1) == 30000, "calculateTime floor");
    require(RetailSideMission::calculateTime({0, 0, 0}, {100000, 0, 0}, 150, 1) == 146000, "calculateTime 1 km");
    require(RetailSideMission::calculateMoney({0, 0, 0}, {100000, 0, 0}, 100, 3) == 300.0f, "calculateMoney");

    // GSSideMissionMenu::ctor dereferences s_currentMission: a null mission is refused.
    Recorder host;
    RetailSideMissionManager manager;
    manager.init(host);
    RetailSideMissionMenu menu;
    bool thrown = false;
    try {
        menu.ctor(host, manager);
    } catch (const RetailSideMissionError&) {
        thrown = true;
    }
    require(thrown, "menu ctor without a current mission");
    // DeliverySideMission::begin reads pickupCheckpoints.data[0]: no pizza shops is refused.
    host.objects[200] = Object{Object::Type::vehicle};
    host.objects[200].metatype = 39;
    host.vehicle = 200;
    host.queues.values[45] = {0};
    manager.update(host, 16);  // step 0 -> 1 (delivery)
    manager.update(host, 5000); // available -> step 2
    manager.confirm();
    manager.update(host, 16);  // start
    thrown = false;
    try {
        manager.update(host, 16); // SideMission::update state 1 -> begin
    } catch (const RetailSideMissionError&) {
        thrown = true;
    }
    require(thrown, "delivery begin without shops");
}
} // namespace

int main()
{
    try {
        size_t steps = 0, tokens = 0;
        testSideMissionCases(steps, tokens);
        testDriveWellCases(steps, tokens);
        testHelpers();
        std::cout << "retail_side_mission: " << sideMissionCases().size() << " side-mission and " << driveWellCases().size()
                  << " drive-well cases, " << steps << " steps, " << tokens << " original tokens matched\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
