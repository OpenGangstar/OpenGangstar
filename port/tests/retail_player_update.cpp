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
        if (seat && seat->driver())
            v.driver = testWord("driver");
        return v;
    }
    std::shared_ptr<RetailCharacterVehicle> seat; // OG-708
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord v) override {
        return seat ? seat : PlayerFixtureHost::vehicleObject(v);
    }
    void lockControls() override { log("CControlManager::lock()"); }
    void cameraFollowPlayer() override { log("CameraManager::enterMode(0)"); } // finishedStopDriving of +372 16
    void justStoleCar(RetailPlayerObjectWord v) override { log("PlayerTest::justStoleCar(" + name(v) + ")"); }
    void immobilize(RetailPlayerObjectWord v) override { log("Vehicle::immobilize(" + testName(v) + ")"); }
    float vehicleSpeed(RetailPlayerObjectWord v) override {
        log("Vehicle::GetSpeed(" + testName(v) + ")");
        return speedValue;
    }
};
using World = FixtureWorld<PlayerHost>;

// OG-708: a car with a driver (Vehicle +696).
struct Seat final : RetailCharacterVehicle {
    RetailCharacter *who = nullptr;
    void setDriver(RetailCharacter *driver) override { who = driver; }
    RetailLevelObject *driver() override { return who; }
    bool isLowVehicle() override { notReached("seat: isLowVehicle"); }
    std::int32_t seatedAnimation() override { notReached("seat: seatedAnimation"); }
    RetailActorHeadingPoint getPosition() override { notReached("seat: getPosition"); }
    RetailActorHeadingPoint getRight() override { notReached("seat: getRight"); }
    RetailActorHeadingPoint getFront() override { notReached("seat: getFront"); }
    RetailSceneMatrix absoluteTransformation() override { notReached("seat: absoluteTransformation"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { notReached("seat: leftDoor"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { notReached("seat: rightDoor"); }
};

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

// OG-700: native cases of the port's deviations from PlayerTest::Update / switchAnim, one frame each. The original's own
// results are in the comments (executed under unicorn: port/build/reviews/OG-700/arm/og700_oracle.py).
struct DeviationWorld {
    std::unique_ptr<World> world = std::make_unique<World>(); // on the heap: several in one function overflow a Debug stack
    World &w = *world;
    std::shared_ptr<TestPlayer> player;
    Observer observer{w.lines};
    DeviationWorld(std::uint32_t flags, std::int32_t animation, std::int32_t next, std::int32_t health) {
        w.weapons.init();
        player = createPlayer(w);
        auto c = wrapCase(1000, 1033, 0, 0, 0);
        c.params[pFlags240] = std::int32_t(flags);
        c.params[pAnim] = animation;
        c.params[pHealth] = health;
        configureCaseWords(w, *player, observer, c.params, c.rand);
        player->setLevelFlags(3);
        configureCaseScene(w, *player, c.params);
        player->nextAnimationWord() = next;
    }
    const Lines &frame(bool ended, bool cinematic = false) {
        if (ended)
            player->movementState().animation.cursor = 101.f;
        w.host.frameTime = 1033;
        w.host.frameEnded = ended;
        w.host.frameCinematic = cinematic;
        w.lines.clear();
        player->update();
        return w.lines;
    }
    std::uint32_t flags() { return player->movementState().movementFlags; }
};
// OG-721: a turn (Character::startTurn) that ends while a scripted walk runs. The original selects the idle 165 with 0x8002
// still set, and the walk never arrives (executed: port/build/reviews/OG-720/arm/og721_oracle.py).
void turnInWalkChecks() {
    const auto turned = [](std::uint32_t flags) {
        DeviationWorld d(flags, 202, -1, 200);
        auto &m = d.player->movementState();
        m.turning = true;
        m.turnSpeed = 8.f;
        const auto back = d.player->getFront(); // GetFront 0x31782d is the negated heading
        m.turnDirection = {-back[0], -back[1], -back[2]}; // the heading is there already: the turn ends in this update
        const auto at = d.player->getPosition(); // the walk goes on for 1000 cm in the same direction
        for (std::size_t i = 0; i < 3; ++i)
            m.destinationCm[i] = at[i] + 1000.f * m.turnDirection[i];
        d.frame(false, true);
        return std::make_pair(d.player->currentAnimationId(), m.turning);
    };
    for (const std::uint32_t walk : {0x8002u, 0x8004u})
        require(turned(walk) == std::make_pair(std::int32_t(202), true), "OG-721: a scripted walk keeps its clip and the turn waits");
    for (const std::uint32_t still : {0x1u, 0x8001u})
        require(turned(still) == std::make_pair(std::int32_t(165), false), "OG-721: without a walk the turn ends in the idle");
}
// OG-746: a walk of the script arrives (0x305188..0x305670) when the square of the distance is below +0x7c, 100 cm at first:
// the walk's bit goes, stop() runs and Character::startTurn(8.0, literal 0x305770) begins the turn.
void walkArrivalChecks() {
    for (const float distance : {99.f, 101.f}) {
        DeviationWorld d(0x8001u, 202, -1, 200);
        auto &m = d.player->movementState();
        require(m.destinationLimitSquared == 10000, "OG-746: Character's own limit is 100 cm");
        const auto at = d.player->getPosition();
        m.destinationCm = {at[0] + distance, at[1], at[2] + 50.f}; // the height does not count (0x305150)
        m.turnDirection = {0.f, 1.f, 0.f};
        m.turnSpeed = 0.f;
        d.frame(false, true);
        const bool there = distance < 100.f;
        require(((m.movementFlags & 0x8000u) == 0) == there && m.turnSpeed == (there ? 8.f : 0.f),
                "OG-746: a walk of " + std::to_string(distance) + " cm: turn speed " + std::to_string(m.turnSpeed));
    }
}
// OG-742: a scripted walk of a cinematic whose Player an NPC blocks. The original stands there for ever.
struct BlockedWalk : DeviationWorld {
    RetailPhysicsOwnerState otherOwner;
    RetailPhysicsBodyData otherData{&otherOwner, RetailPhysicsZBounds{-10000.f, 10000.f}, {0, 0, 0, 0}, false};
    RetailContactFilter filter{nullptr, {}};
    b2Body *other = nullptr;
    std::int32_t time = 1000;
    explicit BlockedWalk(std::uint32_t flags = 0x8002u, std::int32_t category = 5, float distance = 0.8f)
        : DeviationWorld(flags, 202, -1, 200), otherOwner{category, 0, 0, 0} {
        w.physicsWorld.SetContactFilter(&filter);
        b2BodyDef definition;
        definition.userData = &otherData;
        definition.position = player->characterPhysics()->actor().body()->GetPosition() + b2Vec2(distance, 0.f);
        other = w.physicsWorld.CreateBody(&definition);
        b2CircleDef circle;
        circle.radius = 0.4f;
        circle.density = 1.f;
        circle.filter.categoryBits = 4;
        circle.filter.groupIndex = 1;
        other->CreateShape(&circle);
        const auto at = player->getPosition();
        player->movementState().destinationCm = {at[0] + 1000.f, at[1], at[2]};
    }
    ~BlockedWalk() {
        w.physicsWorld.DestroyBody(other);
        w.physicsWorld.SetContactFilter(&b2_defaultFilter);
    }
    b2Body &body() { return *player->characterPhysics()->actor().body(); }
    bool run(std::int32_t ms, std::int32_t step = 100, bool cinematic = true) {
        w.host.frameCinematic = cinematic;
        for (std::int32_t gone = 0; gone < ms; gone += step) {
            w.host.frameTime = time += step;
            player->update();
        }
        return w.owner.passesNpcs;
    }
    std::int32_t contacts() { return w.physicsWorld.GetContactCount(); }
};
void blockedWalkChecks() {
    {
        BlockedWalk d;
        require(!d.run(2000) && d.contacts() == 1, "OG-742: not before 2 seconds");
        require(d.run(100) && d.contacts() == 0, "OG-742: a blocked Player passes through NPCs, and the contact goes at once");
        d.body().SetXForm(d.body().GetPosition() + b2Vec2(0.05f, 0.f), 0.f);
        require(d.run(3000), "OG-742: he passes until the walk is over");
        d.player->movementState().movementFlags &= ~0x8000u; // the arrival, or a skip
        require(!d.run(100) && d.contacts() == 1, "OG-742: after the walk NPCs are solid again at once");
        require(!d.run(5000), "OG-742: standing in a cinematic is not a walk");
    }
    {
        BlockedWalk d;
        d.run(2100);
        require(!d.run(100, 100, false) && d.contacts() == 1, "OG-742: NPCs are solid again after the cinematic");
        require(!d.run(5000, 100, false), "OG-742: outside a cinematic nothing changes");
    }
    {
        BlockedWalk d;
        d.run(2100);
        d.player->movementState().destinationCm[1] += 500.f;
        require(!d.run(100) && d.contacts() == 1, "OG-742: a new destination is a new walk");
        require(!d.run(1900) && d.run(100), "OG-742: the new walk has 2 seconds of its own");
        d.player->movementState().movementFlags |= 0x800u;
        require(!d.run(100), "OG-742: not with the mesh hidden, in a car");
    }
    for (const std::int32_t category : {3, 7, 8}) {
        BlockedWalk d(0x8002u, category);
        require(!d.run(5000) && d.contacts() == 1, "OG-742: a car or a wall is no NPC");
    }
    {
        BlockedWalk away(0x8002u, 5, 3.f);
        require(!away.run(5000), "OG-742: nobody stands at the Player");
        BlockedWalk idle(0x2u);
        require(!idle.run(5000), "OG-742: not without a scripted walk");
        BlockedWalk hitch;
        hitch.run(100);
        require(!hitch.run(5000, 5000) && !hitch.run(1700) && hitch.run(100), "OG-742: a long frame counts as 250 ms");
    }
    {
        BlockedWalk slow; // 11 cm every 1.9 seconds
        for (int i = 0; i < 6; ++i) {
            require(!slow.run(1900), "OG-742: a Player who goes on is not blocked");
            slow.body().SetXForm(slow.body().GetPosition() + b2Vec2(0.f, i % 2 ? -0.11f : 0.11f), 0.f);
        }
        BlockedWalk crawl; // 9 cm in 2 seconds: the guard gives way that slowly
        for (int i = 0; i < 9; ++i) {
            crawl.run(200);
            crawl.body().SetXForm(crawl.body().GetPosition() + b2Vec2(0.f, 0.01f), 0.f);
        }
        require(crawl.run(400), "OG-742: less than 10 cm in 2 seconds is blocked");
    }
    World next; // the owner state of the session outlives its Player
    next.weapons.init();
    next.owner.passesNpcs = true;
    const auto fresh = createPlayer(next);
    require(!next.owner.passesNpcs, "OG-742: a new Player meets NPCs");
}
void deathClipChecks() {
    const std::string ends = "Character::switchCombatAnimation";
    for (const std::int32_t clip : {175, 86}) {
        // The clip of the car's door waits behind the death clip: the original plays it (0x303bd2) and never gets to
        // switchCombatAnimation, whose 86 / 175 case makes 0x2000 (dying) 0x4000 (dead).
        DeviationWorld d(0x2001u, clip, 22, 0);
        d.w.host.combatSwitch = 1;
        require(contains(d.frame(true), ends) && d.player->nextAnimationWord() == -1 && d.player->currentAnimationId() == clip,
                "OG-700: the end of the death clip comes before the clip that waits");
    }
    {
        DeviationWorld alive(0x1u, 175, 22, 300); // not dying: the original's order
        alive.w.host.combatSwitch = 1;
        require(!contains(alive.frame(true), ends) && alive.player->currentAnimationId() == 22,
                "OG-700: without 0x2000 the waiting clip plays first");
        DeviationWorld before(0x2001u, 188, 175, 0); // the death clip itself waits: it plays
        before.w.host.combatSwitch = 1;
        require(!contains(before.frame(true), ends) && before.player->currentAnimationId() == 175 && (before.flags() & 0x6000u) == 0x2000u,
                "OG-700: a waiting death clip plays");
    }
    // A death clip that neither plays nor waits: dead at once (the original keeps 0x2000 and never fails).
    for (const std::int32_t clip : {165, -1, 22}) {
        DeviationWorld lost(0x2001u, clip, -1, 0);
        lost.frame(false);
        require((lost.flags() & 0x6000u) == 0x4000u, "OG-700: a dying Player without a death clip is dead");
    }
    DeviationWorld hidden(0x2801u, 175, -1, 0); // in a car updateAnim does not run: the clip would never end
    hidden.frame(false);
    require((hidden.flags() & 0x6000u) == 0x4000u, "OG-700: a dying Player with a hidden mesh is dead");
    DeviationWorld playing(0x2001u, 86, -1, 0), waiting(0x2001u, 164, 175, 0);
    playing.frame(false);
    waiting.frame(false);
    require((playing.flags() & 0x6000u) == 0x2000u && (waiting.flags() & 0x6000u) == 0x2000u,
            "OG-700: a death clip that plays or waits keeps 0x2000");
}

// OG-701: the lock ContactListener::Add 0x320c64 took for a hit (setPlayerHitByCar) and whose get-up 164 will not come.
void lostHitLockChecks() {
    const std::string unlock = "CControlManager::unlock()";
    const auto held = [](DeviationWorld &d) { return d.player->hitLockHeld && d.player->hitByCar384; };
    {
        DeviationWorld walk(0x80000001u, 188, -1, 200); // the walk to a car replaced the hit clip
        walk.player->setPlayerHitByCar();
        require(contains(walk.frame(false), unlock) && !walk.player->hitLockHeld && !walk.player->hitByCar384 &&
                    !(walk.flags() & 0x80000000u) && !walk.player->lastHitVehicleWord(),
                "OG-701: a hit without a get-up releases the controls");
        require(!contains(walk.frame(false), unlock), "OG-701: the release runs once");
        DeviationWorld unhit(0x1u, 188, -1, 200);
        require(!contains(unhit.frame(false), unlock), "OG-701: no hit, no unlock");
    }
    for (const std::int32_t clip : {17, 21, 164}) { // the get-up is still to come, or running
        DeviationWorld current(0x1u, clip, -1, 200), next(0x1u, 188, clip, 200);
        current.player->setPlayerHitByCar();
        next.player->setPlayerHitByCar();
        require(!contains(current.frame(false), unlock) && held(current) && !contains(next.frame(false), unlock) && held(next),
                "OG-701: a hit clip or get-up that plays or waits keeps the lock");
    }
    {
        DeviationWorld dead(0x4001u, 188, -1, 0), scene(0x1u, 188, -1, 200), car(0x1u, 22, -1, 200);
        dead.player->setPlayerHitByCar();
        require(!contains(dead.frame(false), unlock) && held(dead), "OG-701: a dead Player's lock goes with the failure");
        scene.player->setPlayerHitByCar();
        require(!contains(scene.frame(false, true), unlock) && held(scene), "OG-701: a cinematic keeps its lock");
        require(contains(scene.frame(false, false), unlock), "OG-701: the release follows the cinematic");
        car.player->setPlayerHitByCar();
        car.player->carState().carState = RetailPlayerCarState::openingDoor;
        car.player->scriptState().nearVehicle = testWord("car");
        require(!contains(car.frame(false), unlock) && held(car), "OG-701: a car interaction keeps its lock");
    }
    using namespace RetailPlayerCarState;
    // A car interaction that can never end: the car (+312 / +192), the driver or the clip is gone.
    const auto step = [&](std::int32_t state, std::int32_t clip, bool near, std::int32_t health, bool cinematic) {
        DeviationWorld d(health > 0 ? 0x1u : 0x2001u, clip, -1, health);
        d.player->carState().carState = state;
        d.player->carState().vehicleVisibleInCinematic = true;
        if (near)
            d.player->scriptState().nearVehicle = testWord("car");
        const bool unlocked = contains(d.frame(false, cinematic), unlock);
        return std::make_pair(d.player->carState().carState, unlocked);
    };
    const auto over = std::make_pair(std::int32_t(none), true), silent = std::make_pair(std::int32_t(none), false);
    for (const std::int32_t state : {atDoor, openingDoor, enter, entering, entered, pullDriver, throwingDriver, exitDoor, jumpOut, thrownOut}) {
        require(step(state, 22, false, 200, false) == over, "OG-701: no car, the interaction is over and the controls free");
        require(step(state, 22, false, 200, true) == silent, "OG-701: in a cinematic the lock is the cinematic's");
        require(step(state, 175, false, 0, false) == silent, "OG-701: a dying Player gets no controls");
    }
    {
        DeviationWorld d(0x1u, 3, -1, 200); // the clip at the door stops with the interaction: its end would read the car
        d.player->carState().carState = entering;
        d.frame(false);
        require(d.player->currentAnimationId() == 165 && d.player->nextAnimationWord() == -1, "OG-701: the door clip stops");
    }
    require(step(pullDriver, 22, true, 200, false) == over, "OG-701: no driver to pull out");
    for (const std::int32_t state : {openingDoor, entering, throwingDriver}) {
        require(step(state, 165, true, 200, false) == over, "OG-701: the clip of the step is gone");
        require(step(state, 165, true, 200, true) == std::make_pair(state, false), "OG-701: a cinematic plays its own clips");
    }
    {
        // Case 1 immobilized the car at the door; finishedStopDriving mobilizes only +192.
        const std::string mobilize = "Vehicle::mobilize(car)";
        DeviationWorld held(0x1u, 165, -1, 200), loose(0x1u, 165, -1, 200);
        held.w.host.immobilized = true;
        for (auto *d : {&held, &loose}) {
            d->player->carState().carState = throwingDriver;
            d->player->scriptState().nearVehicle = testWord("car");
        }
        require(contains(held.frame(false), mobilize) && !contains(loose.frame(false), mobilize),
                "OG-701: the car whose driver stays in it goes on");
    }
    {
        DeviationWorld waits(0x1u, 164, 22, 200); // the door clip waits behind an uninterruptible clip
        waits.player->carState().carState = openingDoor;
        waits.player->scriptState().nearVehicle = testWord("car");
        waits.frame(false);
        require(waits.player->carState().carState == openingDoor, "OG-701: a step whose clip waits goes on");
    }
    require(step(openingDoor, 22, true, 200, false).first == openingDoor && step(entering, 11, true, 200, false).first == entering &&
                step(entering, 3, true, 200, false).first == entering && step(throwingDriver, 26, true, 200, false).first == throwingDriver,
            "OG-701: a step whose clip plays goes on");
    DeviationWorld normal(0x1u, 188, -1, 200);
    normal.player->setPlayerHitByCar();
    normal.player->clearPlayerHitByCar(); // the end of the get-up
    require(!contains(normal.frame(false), unlock), "OG-701: the end of the get-up leaves nothing to release");
}
// OG-706: a lock (+0x162) whose target is gone. LevelObject::disable 0x316e81 clears the target alone; the original keeps the
// lock and its camera, and the next armed attack dereferences NULL (isFacingTarget 0x3025cd).
struct LockTarget final : RetailLevelObject {
    using RetailLevelObject::RetailLevelObject;
    std::int32_t levelCategory() override { return 5; }
    RetailActorHeadingPoint getPosition() override { return {10.f, -480.f, 0.f}; }
};
void lostTargetChecks() {
    const std::string follow = "CameraManager::enterMode(0,3e99999a,0)", empty = "Lock::setTarget(null)";
    for (const std::int32_t camera : {1, 0, 2, 3, 4}) // 1 is the lock's camera; the others belong to somebody else
        for (const bool cinematic : {false, true}) {
            DeviationWorld d(0x1u, 165, -1, 200);
            d.w.host.targets.cameraMode = camera;
            d.player->setPlayerTarget(std::make_shared<LockTarget>(d.w.level), false);
            d.player->lockRequested = true;
            d.player->target().setRaw(nullptr); // LevelObject::disable's vt+0xdc
            require(d.player->targetLocked, "OG-706: the raw store leaves the lock");
            const auto lines = d.frame(false, cinematic);
            require(!d.player->targetLocked && !d.player->lockRequested && contains(lines, empty) &&
                        contains(lines, follow) == (camera == 1),
                    "OG-706: a lock without a target is released, and only its own camera leaves");
            require(!contains(d.frame(false, cinematic), empty), "OG-706: the release runs once");
        }
    DeviationWorld free(0x1u, 165, -1, 200);
    require(!contains(free.frame(false), empty), "OG-706: no lock, no release");
}

// OG-708: stopDriving 0x304701 in a car interaction whose car is gone (Vehicle::disable, then the end of a checkpoint).
void lostVehicleChecks() {
    using namespace RetailPlayerCarState;
    const std::string unlock = "CControlManager::unlock()", mobilize = "Vehicle::mobilize(car)";
    for (std::int32_t state = 0; state <= 16; ++state) {
        DeviationWorld d(0x1u, 22, -1, 200);
        d.player->carState().carState = state;
        d.w.host.immobilized = true;
        d.player->scriptState().nearVehicle = testWord("car");
        d.w.lines.clear();
        if (state == none) { // on foot: the original's NULL dereference is still reported
            bool threw = false;
            try {
                d.player->stopDriving(movingOut, true);
            } catch (const std::exception &) {
                threw = true;
            }
            require(threw, "OG-708: stopDriving on foot");
            continue;
        }
        d.player->stopDriving(movingOut, true);
        const bool gettingIn = state <= entered || state == pullDriver || state == throwingDriver;
        require(d.player->carState().carState == none && contains(d.w.lines, unlock) && d.player->currentAnimationId() == 165,
                "OG-708: the interaction, its lock and its clip are over");
        require(contains(d.w.lines, mobilize) == gettingIn, "OG-708: the car at whose door he stood goes on");
    }
    DeviationWorld dying(0x2001u, 175, -1, 0);
    dying.player->carState().carState = exiting;
    dying.player->stopDriving(movingOut, true);
    require(dying.player->carState().carState == none && dying.player->currentAnimationId() == 175,
            "OG-708: a dying Player keeps his death clip");
}

// OG-708: the driver whom the Player throws out stays in Vehicle +696 until the Player sits there. An interaction that ends
// before that takes him out; a driver who still sits there stays.
void thrownDriverChecks() {
    using namespace RetailPlayerCarState;
    const auto stays = [](std::int32_t state, std::int32_t driverClip, bool driverSeated, int how) {
        DeviationWorld d(how == 2 ? 0x2001u : 0x1u, 165, -1, how == 2 ? 0 : 200), other(0x1u, driverClip, -1, 100);
        const auto seat = std::make_shared<Seat>();
        seat->who = other.player.get();
        d.w.host.seat = other.w.host.seat = seat;
        if (driverSeated)
            other.player->carState().vehicle = testWord("car");
        d.player->carState().carState = state;
        d.player->scriptState().nearVehicle = testWord("car");
        if (how == 0)
            d.frame(false); // a cutscene or a checkpoint's Stop took the clip: endLostCarInteraction
        else if (how == 1)
            d.player->stopDriving(movingOut, true);
        else
            d.player->finishedStopDriving(); // Respawn
        require(d.player->carState().carState == none, "OG-708: the interaction is over");
        return seat->who != nullptr;
    };
    for (const int how : {0, 1, 2}) {
        require(!stays(throwingDriver, 24, true, how), "OG-708: the driver being thrown out leaves the car");
        for (const std::int32_t clip : {32, 30, 7})
            require(!stays(entering, clip, true, how), "OG-708: a driver who is still being thrown leaves the car");
        require(!stays(entering, 164, false, how), "OG-708: a driver who has left the car is not its driver");
        require(stays(entering, 24, true, how), "OG-708: a seated driver stays");
        require(stays(openingDoor, 24, true, how), "OG-708: a driver behind a closed door stays");
    }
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
        deathClipChecks();
        turnInWalkChecks();
        walkArrivalChecks();
        blockedWalkChecks();
        lostHitLockChecks();
        lostTargetChecks();
        lostVehicleChecks();
        thrownDriverChecks();
    } catch (const std::exception &e) {
        std::cerr << "native check: " << e.what() << '\n';
        ++failures;
    }
    std::size_t index = 0, lineTotal = 0;
    std::ofstream file;
    if (!dump.empty())
        file.open(dump);
    for (const auto &oc : originalUpdateCases()) {
        try {
            auto lines = replay(oc);
            // OG-700: the case of a dying Player (0x2000, health 0) on the idle clip is the deviation itself: here he
            // becomes dead (0x4000) and the wanted level is cleared. Taken back, the frame is the original's.
            if (index == 6) {
                const auto wanted = std::find(lines.begin(), lines.end(), "WantedLevelManager::_processWantedLevel(unknown8=0)");
                const auto flags = lines.back().find("flags240=00004001");
                require(wanted != lines.end() && flags != std::string::npos, "OG-700: a dying Player on the idle clip is dead");
                lines.back().replace(flags, 17, "flags240=00002001");
                lines.erase(wanted);
            }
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
