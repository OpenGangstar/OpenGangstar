// OG-272: world_host_gs3d.h against the original execution.
//
//   world_host_gs3d_test   drives retailGs3dCheckForDespawn (GS3DStuff::checkForDespawn 0x2dd0c1),
//                          retailGs3dCheckVehicleProximity (0x2dc715), retailGs3dCheckPickableProximity
//                          (0x2deba1), retailItemPickup (Item::pickup 0x2fcff9),
//                          retailVehicleInitializeDriver (Vehicle::initializeDriver 0x30a8bd) and
//                          retailNpcOnDespawn / retailNpcDisable (NPC::OnDespawn 0x2fee69 / NPC::disable
//                          0x2fec29, retail_npc.cpp) over recording callees and compares every call, its
//                          order and the final words with world_host_gs3d_original.inc
//                          (port/build/reviews/OG-272/og272_oracle.py: the retail ARM code under unicorn
//                          with the same configurations). The NaN / inf / boundary positions check the
//                          __aeabi_f* comparisons and the i2f of the despawn limits and Vehicle +928.
#include "world_host_gs3d.h"

#include "retail_game_object_list.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
struct Row {
    const char *section;
    const char *line;
};
const Row originalRows[] = {
#include "world_host_gs3d_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%x", value);
    return text;
}

float fromBits(std::uint32_t bits) {
    float out;
    std::memcpy(&out, &bits, sizeof out);
    return out;
}

std::vector<std::string> split(const std::string &text, char by) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const auto end = text.find(by, start);
        parts.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos)
            return parts;
        start = end + 1;
    }
}

// "config k=v;k=v;..." (keys may repeat: v= / i=).
struct Config {
    std::multimap<std::string, std::string> values;
    explicit Config(const std::string &line) {
        require(line.rfind("config ", 0) == 0, "section without a config row: " + line);
        for (const auto &part : split(line.substr(7), ';')) {
            if (part.empty())
                continue;
            const auto eq = part.find('=');
            require(eq != std::string::npos, "config part " + part);
            values.emplace(part.substr(0, eq), part.substr(eq + 1));
        }
    }
    bool has(const std::string &key) const { return values.count(key) != 0; }
    std::string text(const std::string &key, const std::string &fallback = {}) const {
        const auto it = values.find(key);
        return it == values.end() ? fallback : it->second;
    }
    std::uint32_t hexValue(const std::string &key, std::uint32_t fallback = 0) const {
        return has(key) ? static_cast<std::uint32_t>(std::stoul(text(key), nullptr, 16)) : fallback;
    }
    std::int32_t decimal(const std::string &key) const { return std::stoi(text(key)); }
    std::vector<std::string> all(const std::string &key) const {
        std::vector<std::string> out;
        const auto range = values.equal_range(key);
        for (auto it = range.first; it != range.second; ++it)
            out.push_back(it->second);
        return out;
    }
};

RetailGs3dPoint point(const std::string &text) {
    const auto parts = split(text, ',');
    require(parts.size() == 3, "point " + text);
    RetailGs3dPoint p{};
    for (std::size_t i = 0; i < 3; ++i)
        p[i] = fromBits(static_cast<std::uint32_t>(std::stoul(parts[i], nullptr, 16)));
    return p;
}

// A LevelObject* identity with the words the scenarios give it.
class Handle final : public RetailGameObjectListEntity {
  public:
    explicit Handle(std::string label) : label(std::move(label)) {}
    void update(std::int32_t) override { throw std::logic_error("Handle::update"); }
    const char *name() const override { return label.c_str(); }
    std::int32_t levelCategory() override { return category; }
    bool isDead() override { return dead; }
    std::int32_t metatype() override { throw std::logic_error("Handle::metatype"); }
    void setName(std::string_view) override { throw std::logic_error("Handle::setName"); }

    std::string label;
    std::int32_t category = 0;
    std::uint32_t flags4 = 0;
    bool dead = false;
    RetailGs3dPoint pos{};
    std::int32_t npc428 = 0;
    std::uint32_t npc356 = 0;
    std::int32_t kind240 = 0;
    std::uint32_t flags344 = 0;
    std::int32_t radius928 = 0;
    bool clearLeft = true, clearRight = true;
};

std::string label(RetailGs3dObject object) {
    if (!object)
        return "NULL";
    return static_cast<Handle *>(object)->label;
}
Handle &handle(RetailGs3dObject object) {
    require(object != nullptr, "NULL LevelObject dereferenced");
    return *static_cast<Handle *>(object);
}

// ------------------------------------------------------------------ the GS3DStuff rig
class World final : public RetailGs3dWorld {
  public:
    std::vector<std::string> trace;
    std::deque<Handle> objects;
    Handle *self = nullptr;  // checkForDespawn's object
    Handle *other = nullptr; // a second Vehicle
    Handle *next = nullptr;  // GameObjectManager::despawn's answer
    Handle *target = nullptr;
    Handle *vehicleObject = nullptr;
    Handle sentinel{"0xdeadbeef"};
    bool playerExists = true;
    RetailGs3dPoint playerPos{};
    RetailGs3dObject field368 = nullptr, field312 = nullptr, field316 = nullptr;
    std::uint32_t flags240 = 0;
    bool hasVehicle = false, body = true, shop = false, cinematic = false;
    RetailGs3dPoint civ{}, car{};
    std::vector<Handle *> vehicles, pickables;

    Handle &add(const std::string &name) { return objects.emplace_back(name); }

    std::uint32_t flags4(RetailGs3dObject o) override { return handle(o).flags4; }
    std::int32_t category(RetailGs3dObject o) override { return handle(o).category; }
    bool isDead(RetailGs3dObject o) override {
        trace.push_back("isDead " + label(o));
        return handle(o).dead;
    }
    RetailGs3dPoint position(RetailGs3dObject o) override {
        trace.push_back("GetPosition " + label(o));
        return handle(o).pos;
    }
    std::int32_t npcState428(RetailGs3dObject o) override { return handle(o).npc428; }
    std::uint32_t npcFlags356(RetailGs3dObject o) override { return handle(o).npc356; }
    std::int32_t vehicleKind240(RetailGs3dObject o) override { return handle(o).kind240; }
    std::uint32_t vehicleFlags344(RetailGs3dObject o) override { return handle(o).flags344; }
    std::int32_t vehicleRadius928(RetailGs3dObject o) override { return handle(o).radius928; }
    bool getPlayer() override {
        trace.push_back("GetPlayer");
        return playerExists;
    }
    RetailGs3dPoint playerPosition() override {
        require(playerExists, "playerPosition without a Player");
        trace.push_back("GetPosition player");
        return playerPos;
    }
    bool playerFieldIs(PlayerField field, RetailGs3dObject o) override {
        require(playerExists, "playerFieldIs without a Player");
        switch (field) {
        case PlayerField::moveToTarget368: return field368 == o;
        case PlayerField::nearVehicle312: return field312 == o;
        case PlayerField::lastUsedVehicle316: return field316 == o;
        }
        return false;
    }
    void setPlayerNearVehicle(RetailGs3dObject o) override { field312 = o; }
    RetailGs3dObject playerMoveToTarget() override { return field368; }
    std::uint32_t playerFlags240() override { return flags240; }
    bool playerHasVehicle() override {
        trace.push_back("getVehicle player+4");
        return hasVehicle;
    }
    RetailGs3dPoint playerVehiclePosition() override {
        trace.push_back("getVehicle player");
        return position(vehicleObject);
    }
    RetailGs3dPoint outerCenterCivilian() override { return civ; }
    RetailGs3dPoint outerCenterCar() override { return car; }
    RetailGs3dObject despawn(RetailGs3dObject o) override {
        trace.push_back("despawn " + label(o));
        return next;
    }
    std::size_t vehicleCount() override { return vehicles.size(); }
    RetailGs3dObject vehicle(std::size_t i) override { return vehicles.at(i); }
    std::size_t pickableCount() override { return pickables.size(); }
    RetailGs3dObject pickable(std::size_t i) override { return pickables.at(i); }
    bool isDoorClear(RetailGs3dObject v, bool left) override {
        trace.push_back("isDoorClear " + label(v) + (left ? " 1 " : " 0 ") + (body ? "body" : "NULL"));
        return left ? handle(v).clearLeft : handle(v).clearRight;
    }
    bool hudIsNearShop() override {
        trace.push_back("isNearShop");
        return shop;
    }
    void hudNearCar() override { trace.push_back("nearCar"); }
    void hudNotNearCar() override { trace.push_back("notNearCar"); }
    bool isInCinematic() override {
        trace.push_back("isInCinematic");
        return cinematic;
    }
    void pickup(RetailGs3dObject item) override { trace.push_back("pickup " + label(item)); }
};

std::vector<std::string> runDespawn(const Config &c) {
    World w;
    auto &obj = w.add("obj");
    obj.category = static_cast<std::int32_t>(c.hexValue("cat"));
    obj.flags4 = c.hexValue("flags");
    obj.dead = c.hexValue("dead") != 0;
    if (c.has("pos"))
        obj.pos = point(c.text("pos"));
    obj.npc428 = static_cast<std::int32_t>(c.hexValue("npc428"));
    obj.npc356 = c.hexValue("npc356");
    obj.kind240 = static_cast<std::int32_t>(c.hexValue("kind240"));
    obj.flags344 = c.hexValue("flags344");
    auto &other = w.add("other");
    other.category = 3;
    w.next = &w.add("next");
    if (c.has("civ"))
        w.civ = point(c.text("civ"));
    if (c.has("car"))
        w.car = point(c.text("car"));
    w.playerExists = c.text("player") != "none";
    if (w.playerExists)
        w.playerPos = point(c.text("player"));
    const auto pick = [&](const std::string &key) -> RetailGs3dObject {
        const auto v = c.text(key, "none");
        return v == "self" ? &obj : v == "other" ? &other : nullptr;
    };
    w.field368 = pick("f368");
    w.field312 = pick("f312");
    w.field316 = pick("f316");
    try {
        w.trace.push_back("return " + label(retailGs3dCheckForDespawn(w, &obj)));
    } catch (const std::logic_error &error) {
        require(!w.playerExists, std::string("unexpected throw: ") + error.what());
        require(std::string(error.what()).find("PlayerTest::GetPlayer() is NULL") != std::string::npos, error.what());
        w.trace.push_back("fault NULL player");
    }
    return w.trace;
}

std::vector<std::string> runVehicleProximity(const Config &c) {
    World w;
    w.playerPos = point(c.text("player"));
    w.body = c.decimal("body") != 0;
    w.shop = c.decimal("shop") != 0;
    w.cinematic = c.decimal("cinematic") != 0;
    w.target = &w.add("target");
    w.target->category = 3;
    w.target->dead = c.decimal("moveDead") != 0;
    w.field368 = c.decimal("moveTo") ? w.target : nullptr;
    w.field312 = &w.sentinel;
    std::size_t index = 0;
    for (const auto &entry : c.all("v")) {
        const auto parts = split(entry, '/');
        require(parts.size() == 4 && parts[3].size() == 2, "vehicle entry " + entry);
        auto &v = w.add("v" + std::to_string(index++));
        v.category = 3;
        v.pos = point(parts[0]);
        v.radius928 = std::stoi(parts[1]);
        v.dead = parts[2] != "0";
        v.clearLeft = parts[3][0] == '1';
        v.clearRight = parts[3][1] == '1';
        w.vehicles.push_back(&v);
    }
    retailGs3dCheckVehicleProximity(w);
    w.trace.push_back("+312 " + label(w.field312));
    return w.trace;
}

std::vector<std::string> runPickableProximity(const Config &c) {
    World w;
    w.playerPos = point(c.text("player"));
    w.flags240 = c.hexValue("flags240");
    w.hasVehicle = c.decimal("hasVehicle") != 0;
    w.vehicleObject = &w.add("vehicle");
    w.vehicleObject->category = 3;
    w.vehicleObject->pos = point(c.text("vehicle"));
    std::size_t index = 0;
    for (const auto &entry : c.all("i")) {
        const auto parts = split(entry, '/');
        require(parts.size() == 2, "item entry " + entry);
        auto &item = w.add("i" + std::to_string(index++));
        item.pos = point(parts[0]);
        item.category = std::stoi(parts[1]);
        w.pickables.push_back(&item);
    }
    retailGs3dCheckPickableProximity(w);
    return w.trace;
}

// ------------------------------------------------------------------ Item::pickup
class Pickup final : public RetailItemPickupCallees {
  public:
    std::vector<std::string> trace;
    bool isUnlocked = false, usable = false;
    bool unlocked() override {
        trace.push_back("unlocked");
        return isUnlocked;
    }
    bool isUsable() override {
        trace.push_back("isUsable");
        return usable;
    }
    void add() override { trace.push_back("add"); }
    void playPickupSound() override { trace.push_back("playPickupSound"); }
    void lock() override { trace.push_back("lock"); }
};

std::vector<std::string> runPickup(const Config &c) {
    Pickup p;
    p.isUnlocked = c.decimal("unlocked") != 0;
    p.usable = c.decimal("usable") != 0;
    retailItemPickup(p);
    return p.trace;
}

// ------------------------------------------------------------------ Vehicle::initializeDriver
class Driver final : public RetailVehicleDriverCallees {
  public:
    std::vector<std::string> trace;
    Handle driverHandle{"driver"}, spawnedHandle{"spawned"};
    std::uint32_t flags = 0;
    bool named = false, spawned = false;
    RetailGs3dObject current = nullptr; // +696
    std::uint32_t flags344() override { return flags; }
    bool hasName() override { return named; }
    RetailGs3dObject driver() override { return current; }
    std::int32_t driverMetatype() override { return 0x1234; }
    std::int32_t driverBehavior() override { return 0x56; }
    RetailGs3dObject spawnNpcInVehicle(std::int32_t metatype, std::int32_t behavior) override {
        trace.push_back("spawnNPCInVehicle vehicle " + hex(static_cast<std::uint32_t>(metatype)) + " " +
                        hex(static_cast<std::uint32_t>(behavior)));
        return spawned ? &spawnedHandle : nullptr;
    }
    void setDriver(RetailGs3dObject d) override {
        trace.push_back("setDriver vehicle " + label(d));
        current = d;
    }
    void positionInVehicle(RetailGs3dObject d, bool left) override {
        trace.push_back("positionInVehicle " + label(d) + (left ? " 1" : " 0"));
    }
    void show(RetailGs3dObject d) override { trace.push_back("show " + label(d)); }
};

std::vector<std::string> runInitializeDriver(const Config &c) {
    Driver d;
    d.flags = c.hexValue("flags344");
    d.named = c.decimal("named") != 0;
    d.current = c.decimal("driver") ? &d.driverHandle : nullptr;
    d.spawned = c.decimal("spawned") != 0;
    retailVehicleInitializeDriver(d);
    return d.trace;
}

// The range within which a pursuer is kept: sqrt(dx^2 + dy^2 + dz^2) < 15000 (0x2dd25a / 0x2dd310 __aeabi_fcmplt with
// the literal 0x466a6000 at 0x2dd338), for an NPC of +428 3 with +356 0x200 and for a car of +240 3 with +344 0x1000.
// The object stands far outside the despawn limits, so nothing else keeps it.
void chaseRange() {
    for (const std::string pursuer : {"cat=5;npc428=3;npc356=200", "cat=3;kind240=3;flags344=1000"})
        for (const auto &[at, kept] : {std::pair<std::string, bool>{"466a5fff,0,0", true},
                                       {"466a6000,0,0", false},
                                       {"0,0,466a5fff", true},
                                       {"0,c66a6000,0", false}}) {
            const auto trace = runDespawn(Config("config " + pursuer + ";flags=10;player=0,0,0;pos=" + at));
            require(trace.back() == (kept ? "return obj" : "return next"),
                    "chase range: " + pursuer + " at " + at + ": " + trace.back());
        }
}

// ------------------------------------------------------------------ NPC::OnDespawn / NPC::disable
class Npc final : public RetailNpcDespawnCallees {
  public:
    std::vector<std::string> trace;
    Handle self{"npc"};
    std::deque<Handle> list;
    std::vector<bool> targets;
    bool enabled = true, weapon = false, playerTargets = false;
    std::uint32_t flags = 0;
    std::uint32_t word332 = 0x1111, word336 = 0x2222;

    std::string weaponLabel() const { return weapon ? "weapon" : "NULL"; }
    std::size_t indexOf(RetailGs3dObject o) const {
        for (std::size_t i = 0; i < list.size(); ++i)
            if (&list[i] == o)
                return i;
        throw std::runtime_error("object not in list 0");
    }

    bool isEnabled() override { return enabled; }
    bool hasWeapon() override { return weapon; }
    void removeAndDestroyWeapon() override {
        require(weapon, "RemoveAndDestroy without a weapon");
        trace.push_back("RemoveAndDestroy weapon");
    }
    void clearWeapon() override { weapon = false; }
    std::uint32_t &flags356() override { return flags; }
    void raiseNpcEvent(std::int32_t state) override {
        trace.push_back("raise EvNPC id=16 state=" + std::to_string(state) + " npc=npc");
        trace.push_back("~EvNPC");
    }
    void tagForKill(bool value) override {
        trace.push_back(std::string("tagForKill ") + (value ? "1" : "0") + " flags356=" + hex(flags));
    }
    void taggedKilled() override { trace.push_back("taggedKilled"); }
    void removeAI() override { trace.push_back("removeAI npc"); }
    void clearPathToFollow() override { trace.push_back("setPathToFollow NULL"); }
    void clearActivePath() override { word332 = word336 = 0; }
    void characterOnDespawn() override {
        trace.push_back("Character::OnDespawn flags356=" + hex(flags) + " weapon=" + weaponLabel());
    }
    void characterDisable() override {
        trace.push_back("Character::disable flags356=" + hex(flags) + " +332=" + hex(word332) + " +336=" + hex(word336));
    }
    RetailGs3dObject firstObject() override {
        trace.push_back("GetFirst 0");
        return list.empty() ? nullptr : &list.front();
    }
    RetailGs3dObject nextObject(RetailGs3dObject o) override {
        const auto i = indexOf(o) + 1;
        return i < list.size() ? &list[i] : nullptr;
    }
    std::int32_t category(RetailGs3dObject o) override { return handle(o).category; }
    bool targetsSelf(RetailGs3dObject o) override { return targets.at(indexOf(o)); }
    void clearTarget(RetailGs3dObject o) override { trace.push_back("SetTarget " + label(o) + " NULL"); }
    bool getPlayer() override {
        trace.push_back("GetPlayer");
        return true;
    }
    bool playerTargetsSelf() override { return playerTargets; }
    void playerClearTargetRaw() override { trace.push_back("SetTarget player NULL"); }
    void playerSetTargetNull() override { trace.push_back("_SetTarget NULL 1"); }
};

std::vector<std::string> runNpc(const Config &c, bool disable) {
    Npc n;
    n.enabled = c.decimal("enabled") != 0;
    n.weapon = c.decimal("weapon") != 0;
    n.flags = c.hexValue("flags356");
    n.playerTargets = c.decimal("player") != 0;
    const auto list = c.text("list");
    if (!list.empty()) {
        for (const auto &entry : split(list, ',')) {
            const auto parts = split(entry, '/');
            require(parts.size() == 2, "list entry " + entry);
            auto &o = n.list.emplace_back("o" + std::to_string(n.list.size()));
            o.category = std::stoi(parts[0]);
            n.targets.push_back(parts[1] == "1");
        }
    }
    if (disable)
        retailNpcDisable(n);
    else
        retailNpcOnDespawn(n);
    n.trace.push_back("end flags356=" + hex(n.flags) + " weapon=" + n.weaponLabel());
    return n.trace;
}

std::vector<std::string> run(const std::string &section, const Config &config) {
    const auto kind = section.substr(0, section.find(' '));
    if (kind == "despawn")
        return runDespawn(config);
    if (kind == "vehicleProximity")
        return runVehicleProximity(config);
    if (kind == "pickableProximity")
        return runPickableProximity(config);
    if (kind == "pickup")
        return runPickup(config);
    if (kind == "initializeDriver")
        return runInitializeDriver(config);
    if (kind == "OnDespawn")
        return runNpc(config, false);
    if (kind == "disable")
        return runNpc(config, true);
    throw std::runtime_error("unknown section " + section);
}

std::string join(const std::vector<std::string> &lines) {
    std::string text;
    for (const auto &line : lines)
        text += "\n    " + line;
    return text;
}
} // namespace

int main() {
    try {
        std::map<std::string, std::size_t> kinds;
        std::size_t sections = 0, rows = 0;
        const std::size_t count = sizeof originalRows / sizeof originalRows[0];
        for (std::size_t i = 0; i < count;) {
            const std::string section = originalRows[i].section;
            const Config config(originalRows[i].line);
            std::vector<std::string> expected;
            std::size_t j = i + 1;
            for (; j < count && section == originalRows[j].section; ++j)
                expected.push_back(originalRows[j].line);
            const auto actual = run(section, config);
            require(actual == expected, section + ": expected" + join(expected) + "\n  actual" + join(actual));
            ++kinds[section.substr(0, section.find(' '))];
            ++sections;
            rows += j - i;
            i = j;
        }
        require(rows == count, "row count");
        chaseRange();
        for (const auto &[kind, n] : kinds)
            std::cout << kind << ": " << n << " sections\n";
        std::cout << "world_host_gs3d: " << sections << " sections, " << rows << " original rows matched\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
}
