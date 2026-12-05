// OG-110 PlayerTest::Update 0x304ec9: the outer-update branches the OG-158 fixture
// (tests/retail_player_object.cpp) does not reach, replayed against the native RetailPlayerObject:
// the wanted level (flags240 0x4000 / 0x2000), death through the hit-by-car checks, the hidden
// in-vehicle branch (0x800) and Vehicle::GetSpeed (flags4 bit 4), the closest shop (+320), and the
// scripted walk to a vehicle (+368: the cinematic reset, EvNPCVehicle, PlayerTest::moveTo,
// onTargetReached with the same frame's updateCarInteraction case 1, onTargetCancelled).
// Every case is ORIGINAL ARM execution under unicorn (port/build/reviews/OG-110/og110_cases.py over
// the OG-158 og158_player.py harness); the projected ordered calls through the required-interface /
// observer / virtual boundaries and the state line after every frame must hash to the original
// FNV-1a 64 digest. The rig is the OG-158 test's, shared through tests/retail_player_fixture.h
// (OG-262).
#include "retail_player_fixture.h"

namespace {
using namespace retail_player_fixture;

struct OriginalFrame {
    std::int32_t time, keys, ended, cinematic, moveTo;
};
struct OriginalUpdateCase {
    std::vector<std::int32_t> params;
    std::vector<std::int32_t> rand;
    std::vector<OriginalFrame> frames;
    std::size_t lines;
    std::uint64_t digest;
};
#include "retail_player_update_original.inc"

// The OG-110 words after the shared parameters (retail_player_fixture::Param).
enum UpdateParam {
    pFlags4 = pCommonParamCount, pHitByCar, pInit377, pNear368, pDead, pSpeedValue, pShop, pShopRadius, pShopX,
    pShopY, pShopZ, pNearShop, pLeftDoorOpen
};

// The endpoints the OG-110 families answer (the rest are the fixture's PlayerFixtureHost).
struct PlayerHost final : PlayerFixtureHost {
    using PlayerFixtureHost::PlayerFixtureHost;
    std::int32_t frameMoveTo = 0;
    bool dead = false, leftDoorOpen = false, nearShopState = false;
    float speedValue = 0.f;

    bool hudIsNearShop() override {
        log("CHudManager::isNearShop");
        return nearShopState;
    }
    void hudNearShop() override {
        log("CHudManager::nearShop");
        nearShopState = true;
    }
    void hudNotNearShop() override {
        log("CHudManager::notNearShop");
        nearShopState = false;
    }
    void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord v) override {
        log("EventManager::raise(type=19,id=" + std::to_string(id) + ",vehicle=" + name(v) + ")");
    }
    bool vehicleIsDead(RetailPlayerObjectWord v) override {
        log("Vehicle::isDead(" + testName(v) + ")");
        return dead;
    }
    bool moveTo(RetailPlayerObjectWord v) override {
        log("PlayerTest::moveTo(" + testName(v) + ")");
        return frameMoveTo != 0;
    }
    // ---- RetailPlayerHost (the car interaction): not reached by the on-foot families.
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override {
        RetailPlayerVehicleFields v;
        v.immobilized = immobilized;
        v.leftDoorClosed = !leftDoorOpen;
        return v;
    }
    void lockControls() override { log("CControlManager::lock()"); }
    void justStoleCar(RetailPlayerObjectWord v) override { log("PlayerTest::justStoleCar(" + name(v) + ")"); }
    void immobilize(RetailPlayerObjectWord v) override { log("Vehicle::immobilize(" + testName(v) + ")"); }
    float vehicleSpeed(RetailPlayerObjectWord v) override {
        log("Vehicle::GetSpeed(" + testName(v) + ")");
        return speedValue;
    }
};
using World = FixtureWorld<PlayerHost>;

// The closest Shop: Shop::getRadius is an inline field read (no call); GetPosition is vt+0x30.
struct Shop final : RetailPlayerShop {
    Lines &lines;
    std::int32_t r = 0;
    RetailActorHeadingPoint at{};
    explicit Shop(Lines &l) : lines(l) {}
    std::int32_t radius() override { return r; }
    RetailActorHeadingPoint position() override {
        lines.emplace_back("Shop::GetPosition");
        return at;
    }
    void trigger(bool) override { notReached("Shop::trigger"); }
};

std::string state(World &w, TestPlayer &p) {
    std::ostringstream s;
    s << commonState(p);
    const auto label = [](RetailPlayerObjectWord v) { return testLabel(v); };
    s << " shop=" << (p.closestShop ? "shop" : "null") << " near312=" << label(p.scriptState().nearVehicle)
      << " near368=" << label(p.scriptState().moveToTarget) << " hud=" << int(w.host.nearShopState);
    return s.str();
}

Lines replay(const OriginalUpdateCase &oc) {
    World w;
    w.weapons.init();

    auto player = createPlayer(w);
    Observer observer(w.lines);
    const auto &q = oc.params;
    configureCaseWords(w, *player, observer, q, oc.rand);
    // OG-110 words: LevelObject flags4, unknown384[0], +377, +368, the Vehicle's isDead / GetSpeed
    // answers, the closest Shop and the HUD near-shop state, the left door (+324) opened.
    player->setLevelFlags(std::uint32_t(q[pFlags4]));
    player->hitByCar384 = q[pHitByCar] != 0;
    player->carState().unknown377 = q[pInit377] != 0;
    if (q[pNear368])
        player->scriptState().moveToTarget = testWord("car");
    w.host.dead = q[pDead] != 0;
    w.host.speedValue = real(q[pSpeedValue]);
    w.host.nearShopState = q[pNearShop] != 0;
    Shop shop(w.lines);
    if (q[pShop]) {
        shop.r = q[pShopRadius];
        shop.at = {real(q[pShopX]), real(q[pShopY]), real(q[pShopZ])};
        player->closestShop = &shop;
    }
    if (q[pLeftDoorOpen]) {
        player->carState().door = RetailPlayerDoor::left;
        w.host.leftDoorOpen = true;
    }
    configureCaseScene(w, *player, q);
    Lines out;
    for (std::size_t i = 0; i < oc.frames.size(); ++i) {
        const auto &f = oc.frames[i];
        w.host.frameTime = f.time;
        w.host.frameEnded = f.ended;
        w.host.frameCinematic = f.cinematic;
        w.host.frameMoveTo = f.moveTo;
        for (std::size_t k = 0; k < 4; ++k)
            player->movementKeys[k] = (f.keys >> k) & 1;
        w.lines.clear();
        player->update();
        out.push_back("frame " + std::to_string(i));
        out.insert(out.end(), w.lines.begin(), w.lines.end());
        out.push_back(state(w, *player));
    }
    return out;
}

// OG-262: the two int32 products of PlayerTest::Update that wrap in the original (Thumb `subs` /
// `muls`, then __aeabi_i2f): updateAnim(now - unknown388) at 0x305390 and the closest shop's
// getRadius() * getRadius() at 0x3055c8. Native cases over the on-foot shop configuration
// (flags240 1, flags4 3); the expected values are the two's-complement results the ARM produces.
bool contains(const Lines &lines, const std::string &line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}
OriginalUpdateCase wrapCase(std::int32_t u388, std::int32_t time, std::int32_t shop, std::int32_t radius,
                            std::int32_t nearShop) {
    OriginalUpdateCase c;
    // The shop sits on the Player's scene position (10, 20, 0).
    c.params = {1, 165, 0, 6, 0, 0, 0, 0, 0, 0, 1000, u388, 1, 0, 300, 0, 0, 0, 0, 0, 0, 0,
                3, 0, 0, 0, 0, 0, shop, radius, std::int32_t(bits(10.f)), std::int32_t(bits(20.f)), 0, nearShop, 0};
    c.frames = {{time, 0, 0, 0, 0}};
    c.lines = 0;
    c.digest = 0;
    return c;
}
void wrapChecks() {
    // now - previous: -2147483000 - 2147483000 wraps to 1296; 2147483000 - (-2147483000) to -1296.
    auto lines = replay(wrapCase(2147483000, -2147483000, 0, 0, 0));
    require(contains(lines, "Character::updateAnimation(" + fb(1296.f) + ")"),
            "updateAnim(now - unknown388) wraps (subs + __aeabi_i2f) upward");
    require(lines.back().find(" u388=-2147483000 ") != std::string::npos, "unknown388 = now after the wrap");
    lines = replay(wrapCase(-2147483000, 2147483000, 0, 0, 0));
    require(contains(lines, "Character::updateAnimation(" + fb(-1296.f) + ")"),
            "updateAnim(now - unknown388) wraps (subs + __aeabi_i2f) downward");
    // The control: no wrap.
    lines = replay(wrapCase(1000, 1033, 0, 0, 0));
    require(contains(lines, "Character::updateAnimation(" + fb(33.f) + ")"), "updateAnim(now - unknown388)");

    // radius * radius: 46340^2 = 2147395600 fits (near); 46341^2 = 2147488281 wraps to -2147479015, so
    // the shop under the Player is not near (the HUD leaves near-shop and the shop is dropped).
    lines = replay(wrapCase(1000, 1000, 1, 46340, 0));
    require(contains(lines, "CHudManager::nearShop") && lines.back().find(" shop=shop ") != std::string::npos &&
                lines.back().find(" hud=1") != std::string::npos,
            "getRadius()^2 without the wrap: near the shop");
    lines = replay(wrapCase(1000, 1000, 1, 46341, 1));
    require(!contains(lines, "CHudManager::nearShop") && contains(lines, "CHudManager::notNearShop") &&
                lines.back().find(" shop=null ") != std::string::npos &&
                lines.back().find(" hud=0") != std::string::npos,
            "getRadius()^2 wraps (muls + __aeabi_i2f) to a negative square: not near");
    // 65537^2 = 0x100020001 wraps to 131073 (> 0): near again.
    lines = replay(wrapCase(1000, 1000, 1, 65537, 0));
    require(contains(lines, "CHudManager::nearShop"), "getRadius()^2 wraps to a small positive square: near");
}
} // namespace

int main(int argc, char **argv) {
    std::string dump;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--dump")
            dump = argv[i + 1];
    int failures = 0;
    try {
        wrapChecks();
    } catch (const std::exception &e) {
        std::cerr << "OG-262 wrap check: " << e.what() << '\n';
        ++failures;
    }
    std::size_t index = 0, lineTotal = 0;
    std::ofstream file;
    if (!dump.empty())
        file.open(dump);
    for (const auto &oc : originalUpdateCases()) {
        try {
            const auto lines = replay(oc);
            if (file)
                for (const auto &l : lines)
                    file << index << ": " << l << '\n';
            lineTotal += lines.size();
            if (lines.size() != oc.lines || fnv(lines) != oc.digest) {
                ++failures;
                std::cerr << "case " << index << " differs: " << lines.size() << " lines (original " << oc.lines << ")\n";
            }
        } catch (const std::exception &e) {
            ++failures;
            std::cerr << "case " << index << " threw: " << e.what() << '\n';
        }
        ++index;
    }
    if (failures) {
        std::cerr << failures << " of " << index << " original PlayerTest::Update cases differ\n";
        return 1;
    }
    std::cout << "retail_player_update: " << index << " original multi-frame cases, " << lineTotal
              << " projected lines matched\n";
    return 0;
}
