// OG-424: Vehicle::explode 0x3130a1's tail for the production mission car (retail_mission_car_explosion.h):
// the Vehicle +344 word and Explosion::applyExplosionDamage 0x32f769 over the CityRender victims.
//
// Original evidence (llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so):
//  * Vehicle(int) 0x30aa58..0x30aa5e: +344 = 0x80 << 16; explode reads +344 bits 16 (0x3130ce), 27 (stopSiren
//    0x308171) and 14 (cleanupTargetDetection 0x310881).
//  * applyExplosionDamage 0x32f769: b2World::Query 0x32f7e4 of (position -/+ radius) / 100, 100 shapes; for each
//    owner other than NULL and the source: amount = (int)(damage * clamp((radius - |victim - source|) / radius,
//    0, 1)) and applyDamage vt+0x84 (amount, NULL, true) at 0x32f81c.
//  * PlayerTest::applyDamage 0x30142d: with the bool argument 1 the armor is skipped, +0xe0 -= amount (no clamp).
//  * NPC::applyDamage 0x2fed91: +4 bit 2 -> +0xdc -= amount, notifyAttacked 0x2fed45: EvNPC {16, 9, this}.
//  * OG-426: PlayerTest::applyDamage's seated branch 0x3014a8..0x3014c6: +0xc0 vt+0x84 (Vehicle::applyDamage
//    0x30a2e1) and AchievementManager::recordDamage 0x345881, no +0xe0 store.
// The cp36 case is the scene the opening smoke's Continue from script 36 explodes the pickup in (OG-424 notes:
// the positions logged at the explode frame).
#include "retail_mission_car_explosion.h"
#include "retail_script_error.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

template <class Fn> std::string scriptError(Fn&& fn)
{
    try {
        fn();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

using Victim = RetailCityExplosionVictim;
using Point = std::array<float, 3>;

Victim player(const Point& at, int32_t& health, bool seated = false)
{
    Victim v;
    v.kind = Victim::Kind::player;
    v.name = "Player";
    v.position = at;
    v.health = &health;
    v.seated = seated;
    return v;
}
Victim npc(std::string name, const Point& at, int32_t& health, uint32_t flags4, int32_t category = 0,
           uint32_t flags240 = 0)
{
    Victim v;
    v.kind = Victim::Kind::npc;
    v.name = std::move(name);
    v.position = at;
    v.health = &health;
    v.flags4 = flags4;
    v.flags240 = flags240;
    v.npcCategory = category;
    return v;
}
Victim other(Victim::Kind kind, std::string name, const Point& at)
{
    Victim v;
    v.kind = kind;
    v.name = std::move(name);
    v.position = at;
    return v;
}

// applyExplosionDamage's amount, in the original's single precision (0x32f7ee..0x32f80a).
int32_t amount(const Point& victim, const Point& source, float radius, int32_t damage)
{
    const float dx = victim[0] - source[0], dy = victim[1] - source[1], dz = victim[2] - source[2];
    float factor = (radius - std::sqrt(dx * dx + dy * dy + dz * dz)) / radius;
    factor = factor < 0.0f ? 0.0f : factor;
    factor = factor < 1.0f ? factor : 1.0f;
    return static_cast<int32_t>(static_cast<float>(damage) * factor);
}

struct Events {
    std::vector<std::pair<int32_t, int32_t>> wanted;
    std::vector<std::string> stayBetween;
    RetailCityExplosionReceivers receivers()
    {
        RetailCityExplosionReceivers r;
        r.wantedLevelManager = [this](int32_t word8, int32_t category) { wanted.emplace_back(word8, category); };
        r.stayBetween = [this](std::string_view name) { stayBetween.emplace_back(name); };
        return r;
    }
};

void vehicleWord()
{
    require(retailVehicleCtorFlags344 == 0x800000u, "Vehicle(int) stores 0x80 << 16 into +344");
    for (const auto bit : {retailVehicleRentedFlag344, retailVehicleTargetDetectedFlag344, retailVehicleSirenFlag344})
        require(!(retailVehicleCtorFlags344 & bit), "the constructed word has none of the bits explode reads");
    require(retailVehicleRentedFlag344 == 1u << 16 && retailVehicleTargetDetectedFlag344 == 1u << 14 &&
                retailVehicleSirenFlag344 == 1u << 27,
            "bits 16 (0x3130ce lsls #0xf), 14 and 27");
}

// The cp36 explode frame: the pickup at Marker_PimpCar_C3M2_01, the player near Juan, the two dead Locos.
void cp36()
{
    const Point car{21335.f, -36134.f, 118.694f};
    int32_t playerHealth = 300, juan = 100, loco1 = 0, loco2 = 0;
    std::vector<Victim> victims{player({19904.f, -36589.2f, 118.694f}, playerHealth),
                                npc("Juan_00", {20650.f, -35809.f, 110.f}, juan, 0x240, 2),
                                npc("Loco_01", {20670.f, -35900.f, 118.694f}, loco1, 0x244, 4),
                                npc("Loco_02", {20785.f, -36081.f, 118.694f}, loco2, 0x244, 4),
                                other(Victim::Kind::pedestrian, "pedestrian 14", {17362.3f, -36485.4f, 0.f}),
                                other(Victim::Kind::vehicle, "traffic 35", {16270.1f, -33126.1f, 0.f})};
    for (auto& v : victims) v.zeroIsDead = true; // CityPlayback's health words (vulkan.cpp cityExplosionVictims)
    const auto query = retailCityExplosionQuery(victims, car, 700.f);
    require(query.size() == 3, "the query returns Juan and both Locos (the player's circle ends 681 cm left of it)");
    for (const auto index : query) require(index >= 1 && index <= 3, "only the three NPCs");
    Events events;
    const auto expected2 = amount(victims[3].position, car, 700.f, 800);
    require(expected2 == 168, "Loco_02 552.5 cm away: (int)(800 * 0.2106) = 168");
    require(amount(victims[2].position, car, 700.f, 800) == 0 && amount(victims[1].position, car, 700.f, 800) == 0,
            "Juan and Loco_01 are past 700 cm: amount 0");
    retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800);
    require(playerHealth == 300, "the player is outside the query");
    require(juan == 100, "Juan's +4 (0x240) has no bit 2: NPC::applyDamage applies nothing and raises nothing");
    require(loco1 == 0 && loco2 == 0, "the dead Locos: +0xdc -= amount (0 and 168), held as 0 (dead)");
    require(events.wanted.size() == 2 && events.stayBetween.size() == 2,
            "one EvNPC 9 per Loco, even for amount 0 (notifyAttacked follows the bit-2 test, not the amount)");
    for (const auto& [word8, category] : events.wanted)
        require(word8 == 9 && category == 4, "WantedLevelManager gets EvNPC +8 = 9 with the Loco's +428");
    std::vector<std::string> names = events.stayBetween;
    std::sort(names.begin(), names.end());
    require(names == std::vector<std::string>{"Loco_01", "Loco_02"}, "StayBetween's onEvent sees each Loco");
}

void playerVictim()
{
    const Point car{0.f, 0.f, 0.f};
    // On foot 100 cm away: (int)(800 * 600/700) = 685; armor skipped (bool argument 1), health goes negative.
    int32_t health = 300;
    std::vector<Victim> victims{player({100.f, 0.f, 0.f}, health)};
    Events events;
    retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800);
    require(health == 300 - 685, "PlayerTest::applyDamage: +0xe0 -= 685 with no armor and no clamp");
    // CityPlayback's representation: the same store, a dead player held as 0; a hit that leaves it alive is exact.
    int32_t held = 300, alive = 800;
    std::vector<Victim> heldVictims{player({100.f, 0.f, 0.f}, held), player({100.f, 0.f, 0.f}, alive)};
    for (auto& v : heldVictims) v.zeroIsDead = true;
    retailCityApplyExplosionDamage(heldVictims, events.receivers(), car, 700.f, 800);
    require(held == 0 && alive == 800 - 685, "zeroIsDead: max(health - amount, 0)");
    require(events.wanted.empty() && events.stayBetween.empty(), "the player raises no EvNPC");

    // The circle (0.5 m) reaches into the box: a centre 740 cm out is returned (damage 0). Box2D 2.0.1's broad
    // phase compares quantised bounds (b2BroadPhase: 65535 steps over InitWorld's 4000 m, lower bounds rounded
    // down to even, upper bounds up to odd), so a circle ending 10 cm past the box is still returned; 40 cm past
    // is not.
    int32_t edge = 300, out = 300;
    std::vector<Victim> rim{player({740.f, 0.f, 0.f}, edge)};
    require(retailCityExplosionQuery(rim, car, 700.f).size() == 1, "a circle overlapping the box edge is returned");
    std::vector<Victim> quantised{player({760.f, 0.f, 0.f}, out)};
    require(retailCityExplosionQuery(quantised, car, 700.f).size() == 1, "the broad phase's quantised bounds");
    std::vector<Victim> past{player({790.f, 0.f, 0.f}, out)};
    require(retailCityExplosionQuery(past, car, 700.f).empty(), "a circle 40 cm past the box edge is not returned");
    // The box is square: a corner 650/650 cm away (919 cm) is in the query with amount 0.
    std::vector<Victim> corner{player({650.f, 650.f, 0.f}, edge)};
    require(retailCityExplosionQuery(corner, car, 700.f).size() == 1, "the query box, not the radius, selects");
    retailCityApplyExplosionDamage(corner, events.receivers(), car, 700.f, 800);
    require(edge == 300, "beyond the radius: applyDamage(0) changes nothing");

}

// OG-426: PlayerTest::applyDamage's seated branch (0x30146a..0x3014c6): +0xf0 bit 0x400 with +0xc0 passes the
// amount to the vehicle's applyDamage (vt+0x84, Vehicle::applyDamage 0x30a2e1) and to
// AchievementManager::recordDamage 0x345881, and writes no +0xe0. The body is queried where it stays while the
// player drives (Character::removeCollisions only clears the filter).
void seatedPlayer()
{
    const Point car{0.f, 0.f, 0.f};
    struct Seated : Events {
        std::vector<int32_t> vehicle, recorded;
        RetailCityExplosionReceivers receivers()
        {
            auto r = Events::receivers();
            r.vehicleApplyDamage = [this](int32_t amount) { vehicle.push_back(amount); };
            r.recordDamage = [this](int32_t amount) { recorded.push_back(amount); };
            return r;
        }
    };
    // The body 300 cm from the car (where the player got in): (int)(800 * 400/700) = 457.
    int32_t health = 0; // the effects' +0xe0 = 0 already ran (0x31333e)
    std::vector<Victim> driving{player({300.f, 0.f, 0.f}, health, true)};
    driving[0].zeroIsDead = true;
    require(retailCityExplosionQuery(driving, car, 700.f).size() == 1, "the seated player's circle is in the query");
    Seated seated;
    retailCityApplyExplosionDamage(driving, seated.receivers(), car, 700.f, 800);
    require(seated.vehicle == std::vector<int32_t>{457} && seated.recorded == std::vector<int32_t>{457},
            "the seated branch: Vehicle::applyDamage(457), then recordDamage(457)");
    require(health == 0, "the seated branch writes no +0xe0");
    require(seated.wanted.empty() && seated.stayBetween.empty(), "the player raises no EvNPC");
    // The seated branch takes no armor and no clamp: a live seated player's +0xe0 is untouched.
    int32_t alive = 250;
    std::vector<Victim> liveDriving{player({300.f, 0.f, 0.f}, alive, true)};
    Seated live;
    retailCityApplyExplosionDamage(liveDriving, live.receivers(), car, 700.f, 800);
    require(alive == 250 && live.vehicle.size() == 1 && live.recorded.size() == 1, "seated: +0xe0 untouched");
    // Beyond the radius in the box: the branch still runs, with amount 0 (setMaxStat(18, 0) keeps the maximum).
    std::vector<Victim> corner{player({650.f, 650.f, 0.f}, health, true)};
    Seated cornered;
    retailCityApplyExplosionDamage(corner, cornered.receivers(), car, 700.f, 800);
    require(cornered.vehicle == std::vector<int32_t>{0} && cornered.recorded == std::vector<int32_t>{0},
            "seated in the box past the radius: amount 0");
    // The body where the player got in, far from where the car exploded: not in the query, nothing called.
    std::vector<Victim> farDriving{player({5000.f, 0.f, 0.f}, health, true)};
    Seated far;
    require(retailCityExplosionQuery(farDriving, car, 700.f).empty(), "a seated body out of reach is no victim");
    retailCityApplyExplosionDamage(farDriving, far.receivers(), car, 700.f, 800);
    require(far.vehicle.empty() && far.recorded.empty(), "out of reach: neither callee");
    // Without the seated callees bound, a seated player in the query is a logic error before anything is applied.
    Events unbound;
    bool threw = false;
    try {
        retailCityApplyExplosionDamage(driving, unbound.receivers(), car, 700.f, 800);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "a seated player needs Vehicle::applyDamage and recordDamage");
    // The seated player does not stop the explosion any more (OG-424's strict stop).
    require(scriptError([&] { retailCityApplyExplosionDamage(driving, seated.receivers(), car, 700.f, 800); }).empty(),
            "no unbound-host stop for a seated player");
}

void strictVictims()
{
    const Point car{0.f, 0.f, 0.f};
    Events events;
    const auto stops = [&](std::vector<Victim> victims, const std::string& fragment, const std::string& what) {
        std::vector<int32_t> before;
        for (const auto& v : victims) before.push_back(v.health ? *v.health : 0);
        const auto error = scriptError([&] { retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800); });
        require(error.find("unbound host: Explosion::applyExplosionDamage 0x0032f769 (") == 0 &&
                    error.find(fragment) != std::string::npos,
                what + ": " + error);
        for (size_t i = 0; i < victims.size(); ++i)
            require(!victims[i].health || *victims[i].health == before[i], what + ": nothing applied before the stop");
        require(events.wanted.empty() && events.stayBetween.empty(), what + ": no event");
    };
    int32_t playerHealth = 300, alive = 100, dead = 0;
    // The player (owned) first, then the unowned victim: the preflight stops before the player is damaged.
    stops({player({0.f, 100.f, 0.f}, playerHealth), other(Victim::Kind::pedestrian, "pedestrian 3", {200.f, 0.f, 0.f})},
          "pedestrian 3: an ambient pedestrian", "a pedestrian in the box");
    stops({other(Victim::Kind::vehicle, "aVan_00", {500.f, 300.f, 0.f})}, "aVan_00: a Vehicle", "a Vehicle in reach");
    stops({other(Victim::Kind::vehicle, "aVan_00", {699.f, 0.f, 0.f})}, "aVan_00: a Vehicle", "a Vehicle 1 cm inside the radius");
    // OG-477: a Vehicle at or beyond the radius takes amount 0 (Vehicle::applyDamage stores health - 0): owned, even with
    // its position in the query box (the cp36 parked SpawnPoint car, 709.7 cm from the pickup).
    for (const Point at : {Point{700.f, 0.f, 0.f}, Point{677.f, 213.f, 0.f}, Point{1500.f, 0.f, 0.f}, Point{600.f, 0.f, 400.f}}) {
        std::vector<Victim> unharmed{other(Victim::Kind::vehicle, "parked 8", at)};
        require(retailCityExplosionQuery(unharmed, car, 700.f).empty(), "a Vehicle at or beyond the radius is no victim");
        retailCityApplyExplosionDamage(unharmed, events.receivers(), car, 700.f, 800);
    }
    // A live NPC without bit 2, a dead bit-2 NPC and far objects are owned.
    std::vector<Victim> owned{npc("Juan_00", {200.f, 0.f, 0.f}, alive, 0x240), npc("Loco_02", {0.f, 200.f, 0.f}, dead, 0x244),
                              other(Victim::Kind::pedestrian, "pedestrian 9", {2000.f, 0.f, 0.f}),
                              other(Victim::Kind::vehicle, "aVan_00", {1800.f, 0.f, 0.f})};
    retailCityApplyExplosionDamage(owned, events.receivers(), car, 700.f, 800);
    require(alive == 100 && dead == -amount({0.f, 200.f, 0.f}, car, 700.f, 800),
            "Juan untouched, the dead Loco loses the amount");
    require(events.wanted.size() == 1 && events.stayBetween == std::vector<std::string>{"Loco_02"},
            "the dead Loco's EvNPC only");
}

// OG-427: the ambient victims in the CityRender world (worldBody): a SpawnPoint pedestrian with its body takes
// NPC::applyDamage 0x2fed91 (+4 bit 2: +0xdc -= amount unclamped, then notifyAttacked(NULL): EvNPC 9 through the
// application EventManager, not the OG-424 receivers), a Vehicle its Vehicle::applyDamage 0x30a2e1 once per shape the
// world query returns. The world query is the caller's (the CityRender b2World); here a fixed shape list.
Victim worldPedestrian(std::string name, const Point& at, int32_t& health, uint32_t flags4, int& attacked,
                       int32_t category = 0, uint32_t flags240 = 0)
{
    Victim v = npc(std::move(name), at, health, flags4, category, flags240);
    v.kind = Victim::Kind::pedestrian;
    v.worldBody = true;
    v.notifyAttacked = [&attacked] { ++attacked; };
    return v;
}
Victim worldVehicle(std::string name, const Point& at, std::vector<int32_t>& applied)
{
    Victim v = other(Victim::Kind::vehicle, std::move(name), at);
    v.worldBody = true;
    v.vehicleApplyDamage = [&applied](int32_t amount) { applied.push_back(amount); };
    return v;
}

void ambientVictims()
{
    const Point car{0.f, 0.f, 0.f};
    // The query order: the scratch Characters, then the world shapes as the world query returns them.
    int32_t playerHealth = 300, man = 100, cop = 100, far = 100;
    int manAttacked = 0, copAttacked = 0, farAttacked = 0;
    std::vector<int32_t> traffic, parked;
    std::vector<Victim> victims{player({0.f, 300.f, 0.f}, playerHealth),
                                worldPedestrian("SpawnPoint pedestrian 2", {100.f, 0.f, 0.f}, man, 0x2c7, manAttacked),
                                worldPedestrian("SpawnPoint pedestrian 5", {0.f, -200.f, 0.f}, cop, 0x2c3, copAttacked, 3),
                                worldVehicle("SpawnPoint vehicle 7", {350.f, 0.f, 0.f}, traffic),
                                worldVehicle("SpawnPoint vehicle 9", {650.f, 650.f, 0.f}, parked),
                                worldPedestrian("SpawnPoint pedestrian 11", {3000.f, 0.f, 0.f}, far, 0x2c7, farAttacked)};
    std::vector<std::array<float, 4>> boxes;
    const std::vector<size_t> shapes{3, 1, 3, 4, 2, 3}; // the traffic car's three bodies, the parked car's one
    const RetailCityExplosionWorldQuery world = [&](float lx, float ly, float ux, float uy) {
        boxes.push_back({lx, ly, ux, uy});
        return shapes;
    };
    const auto query = retailCityExplosionQuery(victims, car, 700.f, world);
    require(query == std::vector<size_t>{0, 3, 1, 3, 4, 2, 3}, "the scratch player, then the world shapes in order");
    require(boxes.size() == 1 && boxes[0] == std::array<float, 4>{-7.f, -7.f, 7.f, 7.f},
            "the world query's box is the scratch query's (position -/+ radius) / 100");
    Events events;
    retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800, world);
    require(playerHealth == 300 - amount({0.f, 300.f, 0.f}, car, 700.f, 800), "the player as before (OG-424)");
    require(man == 100 - 685 && manAttacked == 1,
            "PedMan (+4 0x2c7: bit 2) 100 cm away: NPC::applyDamage(685) unclamped, one notifyAttacked");
    require(cop == 100 && copAttacked == 0, "a pedestrian whose +4 lacks bit 2: NPC::applyDamage applies and raises nothing");
    const auto trafficAmount = amount({350.f, 0.f, 0.f}, car, 700.f, 800);
    require(trafficAmount == 400 && traffic == std::vector<int32_t>{400, 400, 400},
            "the traffic car's Vehicle::applyDamage once per returned shape (three bodies), amount 400 at 350 cm");
    require(parked == std::vector<int32_t>{0}, "a Vehicle in the box past the radius: Vehicle::applyDamage(0)");
    require(far == 100 && farAttacked == 0, "a world pedestrian the world query does not return is no victim");
    require(events.wanted.empty() && events.stayBetween.empty(),
            "a pedestrian's EvNPC goes through its notifyAttacked (the AIManager), not the OG-424 receivers");

    // A pedestrian already dead (its body not yet released): the store and the raise still run.
    int32_t dead = -20, deadAttacked = 0;
    std::vector<Victim> lying{worldPedestrian("SpawnPoint pedestrian 1", {0.f, 100.f, 0.f}, dead, 0x2c7, deadAttacked)};
    retailCityApplyExplosionDamage(lying, events.receivers(), car, 700.f, 800,
                                   [](float, float, float, float) { return std::vector<size_t>{0}; });
    require(dead == -20 - 685 && deadAttacked == 1, "a dead pedestrian: +0xdc -= amount again, EvNPC 9 again");

    // Strictness: the bindings are logic errors; nothing is applied first. (OG-689: a pedestrian getting out of a car is
    // no stop any more, inVehicleVictims below.)
    const auto logicError = [](const std::function<void()>& call) {
        try {
            call();
        } catch (const std::logic_error&) {
            return true;
        }
        return false;
    };
    int32_t unbound = 100;
    int ignored = 0;
    std::vector<Victim> noNotify{worldPedestrian("SpawnPoint pedestrian 6", {100.f, 0.f, 0.f}, unbound, 0x2c7, ignored)};
    noNotify[0].notifyAttacked = nullptr;
    const auto one = [](float, float, float, float) { return std::vector<size_t>{0}; };
    require(logicError([&] { retailCityApplyExplosionDamage(noNotify, events.receivers(), car, 700.f, 800, one); }) &&
                unbound == 100,
            "a bit-2 world pedestrian without its notifyAttacked is a logic error");
    std::vector<int32_t> none;
    std::vector<Victim> noDamage{worldVehicle("SpawnPoint vehicle 3", {100.f, 0.f, 0.f}, none)};
    noDamage[0].vehicleApplyDamage = nullptr;
    require(logicError([&] { retailCityApplyExplosionDamage(noDamage, events.receivers(), car, 700.f, 800, one); }),
            "a world Vehicle without its Vehicle::applyDamage is a logic error");
    std::vector<Victim> noWorld{worldVehicle("SpawnPoint vehicle 3", {100.f, 0.f, 0.f}, none)};
    require(logicError([&] { retailCityExplosionQuery(noWorld, car, 700.f); }),
            "world-body victims without the world query are a logic error");
    int32_t scratchHealth = 300;
    std::vector<Victim> wrong{player({5000.f, 0.f, 0.f}, scratchHealth), worldVehicle("V", {100.f, 0.f, 0.f}, none)};
    require(logicError([&] { retailCityExplosionQuery(wrong, car, 700.f, one); }) &&
                logicError([&] {
                    retailCityExplosionQuery(wrong, car, 700.f, [](float, float, float, float) { return std::vector<size_t>{7}; });
                }),
            "a world query naming a scratch victim or no victim is a logic error");
    require(none.empty(), "nothing applied by the failed calls");
    // A world-body victim of a scratch kind is a logic error.
    std::vector<Victim> worldPlayer{player({0.f, 0.f, 0.f}, scratchHealth)};
    worldPlayer[0].worldBody = true;
    require(logicError([&] { retailCityExplosionQuery(worldPlayer, car, 700.f, one); }), "a world-body player");
}
// OG-689: a category 5 victim with +236 bit 0x10000 (a police car's crew during its exit clip): 0x32f8ea..0x32f93c after
// its vt+0x84 applyDamage. A survivor only takes the damage (0x32f8fc bgt to the next owner); one left at health <= 0 has
// +4 bit 2 (value 2) cleared, its scene node and then its shadow hidden, and Lock's target cleared when it is the target.
struct InVehicleWords {
    uint32_t flags4 = 0x2c7;
    bool locked = false;
    std::vector<std::string> calls;
    RetailCityExplosionInVehicle rows()
    {
        RetailCityExplosionInVehicle r;
        r.flags4 = &flags4;
        r.setSceneVisible = [this](bool visible) {
            calls.push_back((visible ? "scene shown, +4 " : "scene hidden, +4 ") + std::to_string(flags4));
        };
        r.setShadowVisible = [this](bool visible) { calls.push_back(visible ? "shadow shown" : "shadow hidden"); };
        r.lockTarget = [this] {
            calls.push_back("lock read");
            return locked;
        };
        r.clearLockTarget = [this] { calls.push_back("lock cleared"); };
        return r;
    }
};

void inVehicleVictims()
{
    const Point car{0.f, 0.f, 0.f};
    const Point near{100.f, 0.f, 0.f}, far{650.f, 0.f, 0.f};
    const auto all = [](size_t count) {
        return [count](float, float, float, float) {
            std::vector<size_t> out;
            for (size_t i = 0; i < count; ++i) out.push_back(i);
            return out;
        };
    };
    const std::vector<std::string> hidden{"scene hidden, +4 " + std::to_string(0x2c5), "shadow hidden", "lock read"};
    const auto officer = [](const Point& at, int32_t& health, int& attacked, InVehicleWords& words, uint32_t flags240 = 0x10000,
                            uint32_t flags4 = 0x2c7) {
        words.flags4 = flags4;
        auto v = worldPedestrian("SpawnPoint pedestrian 4", at, health, flags4, attacked, 3, flags240);
        v.inVehicle = words.rows();
        return v;
    };
    Events events;
    { // The survivor, and the victim after it in the query: the loop goes on.
        int32_t health = 100, nextHealth = 100;
        int attacked = 0, nextAttacked = 0;
        InVehicleWords words;
        std::vector<Victim> victims{officer(far, health, attacked, words),
                                    worldPedestrian("SpawnPoint pedestrian 5", near, nextHealth, 0x2c7, nextAttacked)};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800, all(2));
        require(health == 100 - amount(far, car, 700.f, 800) && health > 0 && attacked == 1,
                "a survivor getting out of a car takes NPC::applyDamage and its notifyAttacked");
        require(words.flags4 == 0x2c7 && words.calls.empty(), "a survivor keeps +4, its nodes and the lock (0x32f8fc)");
        require(nextHealth == 100 - 685 && nextAttacked == 1, "the owner after the survivor takes the blast too");
    }
    { // Dead: +4 first, the scene node, the shadow, the Lock test, in this order; the next owner takes the blast.
        int32_t health = 100, nextHealth = 100;
        int attacked = 0, nextAttacked = 0;
        InVehicleWords words;
        std::vector<Victim> victims{officer(near, health, attacked, words),
                                    worldPedestrian("SpawnPoint pedestrian 5", near, nextHealth, 0x2c7, nextAttacked)};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800, all(2));
        require(health == 100 - 685 && attacked == 1, "the dead one took the damage and raised its EvNPC 9 first");
        require(words.flags4 == 0x2c5, "0x32f902 bics #2: +4 bit 2 (value 2) only");
        require(words.calls == hidden, "0x32f90c..0x32f932: the scene, the shadow, then Lock's target (another one: kept)");
        require(nextHealth == 100 - 685 && nextAttacked == 1, "the owner after the dead one takes the blast too");
    }
    { // Dead and Lock's target: Lock::setTarget(NULL) 0x32f93c. Health exactly 0 is dead (0x32f8fc bgt).
        int32_t health = amount(near, car, 700.f, 800);
        int attacked = 0;
        InVehicleWords words;
        words.locked = true;
        std::vector<Victim> victims{officer(near, health, attacked, words)};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800, all(1));
        auto expected = hidden;
        expected.push_back("lock cleared");
        require(health == 0 && words.calls == expected, "the lock's target dead at health 0: Lock::setTarget(NULL)");
    }
    { // Two of its shapes (or two blasts): the second pass hides it again, as the original's loop does.
        int32_t health = 100;
        int attacked = 0;
        InVehicleWords words;
        std::vector<Victim> victims{officer(near, health, attacked, words)};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800,
                                       [](float, float, float, float) { return std::vector<size_t>{0, 0}; });
        require(health == 100 - 2 * 685 && words.flags4 == 0x2c5 && words.calls.size() == 2 * hidden.size(),
                "the loop has no once-only test");
    }
    { // Without the bit (seated 0x400 only, or the exit over): a dead one stays shown.
        int32_t health = 100;
        int attacked = 0;
        InVehicleWords words;
        std::vector<Victim> victims{officer(near, health, attacked, words, 0x400)};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800, all(1));
        require(health < 0 && words.flags4 == 0x2c7 && words.calls.empty(), "+236 0x400 is not bit 0x10000 (0x32f8f0)");
    }
    { // Already dead without +4 bit 2 (value 4): NPC::applyDamage stores nothing, the branch still hides it.
        int32_t health = 0;
        int attacked = 0;
        InVehicleWords words;
        std::vector<Victim> victims{officer(near, health, attacked, words, 0x10000, 0x2c3)};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800, all(1));
        require(health == 0 && attacked == 0 && words.flags4 == 0x2c1 && words.calls.size() == hidden.size(),
                "the branch reads the health, not whether this blast did damage");
    }
    // Each unbound row is a logic error with nothing applied, the player before it in the query included.
    for (int missing = 0; missing < 5; ++missing) {
        int32_t playerHealth = 300, health = 100;
        int attacked = 0;
        InVehicleWords words;
        std::vector<Victim> victims{player({0.f, 100.f, 0.f}, playerHealth), officer(near, health, attacked, words)};
        auto& rows = victims[1].inVehicle;
        if (missing == 0) rows.flags4 = nullptr;
        if (missing == 1) rows.setSceneVisible = nullptr;
        if (missing == 2) rows.setShadowVisible = nullptr;
        if (missing == 3) rows.lockTarget = nullptr;
        if (missing == 4) rows.clearLockTarget = nullptr;
        bool threw = false;
        try {
            retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800,
                                           [](float, float, float, float) { return std::vector<size_t>{1}; });
        } catch (const std::logic_error&) {
            threw = true;
        }
        require(threw && playerHealth == 300 && health == 100 && attacked == 0 && words.flags4 == 0x2c7 &&
                    words.calls.empty(),
                "an unbound dead-in-vehicle row " + std::to_string(missing) + " fails before anything is applied");
    }
    { // A script NPC takes the same branch (category 5).
        int32_t health = 100;
        InVehicleWords words;
        int attacked = 0;
        auto driver = npc("Driver", near, health, 0x2c7, 0, 0x10000);
        driver.notifyAttacked = [&attacked] { ++attacked; };
        driver.inVehicle = words.rows();
        std::vector<Victim> victims{driver};
        retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800);
        require(health == 100 - 685 && attacked == 1 && words.flags4 == 0x2c5 && words.calls == hidden,
                "a script NPC with +236 bit 0x10000");
    }
}

// OG-509 review: a live script NPC with +4 bit 2 is no stop any more: NPC::applyDamage 0x2fed91, then its
// notifyAttacked (the melee AI's EvNPC 9 through the AIManager: the WantedLevelManager and its own controller), then the
// StayBetween conditions; the receivers' WantedLevelManager is not called for it (one raise). A dead one's EvNPC stays
// the receivers'. Without its notifyAttacked a live one is a logic error before anything is applied.
bool throwsLogicError(const std::function<void()>& call)
{
    try {
        call();
    } catch (const std::logic_error&) {
        return true;
    }
    return false;
}

void liveTaggedNpc()
{
    const Point car{0.f, 0.f, 0.f};
    int32_t alive = 100, dead = 0, untagged = 100;
    int attacked = 0, deadAttacked = 0;
    std::vector<Victim> victims{npc("Loco_01", {200.f, 0.f, 0.f}, alive, 0x244, 5),
                                npc("Loco_02", {0.f, 200.f, 0.f}, dead, 0x244, 5),
                                npc("Juan_00", {0.f, -200.f, 0.f}, untagged, 0x240, 5)};
    victims[0].zeroIsDead = victims[1].zeroIsDead = victims[2].zeroIsDead = true;
    victims[0].notifyAttacked = [&] {
        require(alive == 0, "notifyAttacked ran before NPC::applyDamage's store");
        ++attacked;
    };
    victims[1].notifyAttacked = [&] { ++deadAttacked; };
    victims[2].notifyAttacked = [&] { ++deadAttacked; };
    Events events;
    retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800);
    require(alive == 0 && attacked == 1, "the live tagged NPC: the damage (held at 0), then its notifyAttacked once");
    require(deadAttacked == 0 && untagged == 100, "the dead NPC's and the untagged NPC's notifyAttacked are not called");
    require(events.wanted == std::vector<std::pair<int32_t, int32_t>>{{9, 5}},
            "the receivers' WantedLevelManager takes the dead NPC's EvNPC only");
    require(events.stayBetween == std::vector<std::string>{"Loco_01", "Loco_02"},
            "the StayBetween conditions take both tagged NPCs' EvNPC");
    int32_t again = 100;
    std::vector<Victim> unbound{npc("Loco_03", {200.f, 0.f, 0.f}, again, 0x244)};
    Events none;
    require(throwsLogicError([&] { retailCityApplyExplosionDamage(unbound, none.receivers(), car, 700.f, 800); }) && again == 100 &&
                none.wanted.empty() && none.stayBetween.empty(),
            "a live tagged NPC without notifyAttacked is a logic error, nothing applied");
}

// OG-509 review: a Vehicle without `worldBody` whose vehicleShapes is bound (a car pose without its Vehicle): returned
// once per shape the count gives for the scratch query's box, after the Characters; damaged that many times. At or beyond
// the radius it is no victim (its count is not asked). Without its vehicleApplyDamage: a logic error.
void poseVehicle()
{
    const Point car{0.f, 0.f, 0.f};
    int32_t playerHealth = 300;
    std::vector<int32_t> applied;
    std::vector<std::array<float, 4>> boxes;
    Victim pose = other(Victim::Kind::vehicle, "aHummer_00", {500.f, 300.f, 0.f});
    pose.vehicleShapes = [&](float lx, float ly, float ux, float uy) {
        boxes.push_back({lx, ly, ux, uy});
        return size_t{3};
    };
    pose.vehicleApplyDamage = [&](int32_t amount) { applied.push_back(amount); };
    Victim beyond = pose;
    beyond.name = "aCooper_00";
    beyond.position = {700.f, 0.f, 0.f};
    beyond.vehicleShapes = [](float, float, float, float) -> size_t {
        throw std::runtime_error("the count of a Vehicle beyond the radius was asked");
    };
    std::vector<Victim> victims{player({0.f, 100.f, 0.f}, playerHealth), pose, beyond};
    require(retailCityExplosionQuery(victims, car, 700.f) == std::vector<size_t>{0, 1, 1, 1},
            "the scratch player, then the pose Vehicle once per shape");
    require(!boxes.empty() && boxes[0] == std::array<float, 4>{-7.f, -7.f, 7.f, 7.f}, "its count is asked for the query box");
    Events events;
    retailCityApplyExplosionDamage(victims, events.receivers(), car, 700.f, 800);
    const auto each = amount({500.f, 300.f, 0.f}, car, 700.f, 800);
    require(applied == std::vector<int32_t>(3, each), "the pose Vehicle's Vehicle::applyDamage once per shape");
    std::vector<Victim> noDamage{pose};
    noDamage[0].vehicleApplyDamage = nullptr;
    require(throwsLogicError([&] { retailCityApplyExplosionDamage(noDamage, events.receivers(), car, 700.f, 800); }),
            "a pose Vehicle without its Vehicle::applyDamage");
    std::vector<Victim> none{pose};
    none[0].vehicleShapes = [](float, float, float, float) { return size_t{0}; };
    applied.clear();
    retailCityApplyExplosionDamage(none, events.receivers(), car, 700.f, 800);
    require(applied.empty(), "a pose Vehicle none of whose shapes is in the box takes no damage");
}
} // namespace

int main()
{
    try {
        vehicleWord();
        cp36();
        playerVictim();
        seatedPlayer();
        strictVictims();
        ambientVictims();
        inVehicleVictims();
        liveTaggedNpc();
        poseVehicle();
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_car_explosion: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_mission_car_explosion: " << checks << " checks passed\n";
    return 0;
}
