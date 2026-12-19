// city_collision_test (OG-448 split): the player's lock, camera tap lock and punch.
#include "city_collision_fixture.h"
#include "retail_device_screen.h"

namespace city_collision {
namespace {
// OG-449 / OG-451 fixtures: the OG-447 fight (Loco_00 / Loco_01 faction 2, +4 0x244; Juan_00 faction 1, +4 0x240)
// seen by a camera behind the player, who stands at the origin facing -Y. OG-508: on the device screen (569 x 320,
// the camera's aspect and the touch points' units; retail_device_screen.h).
const RetailDeviceScreen& tapScreen() { return retailProcessDeviceScreen(); }
struct TapLockFixture {
    CityTerrain terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    // OG-448: the opening on the heap (city_collision_fixture.h), so that a case can hold two fixtures.
    std::unique_ptr<CityOpening> openingOwner = heapOpening([] { return armedTestOpening(0); });
    CityOpening& opening = *openingOwner;
    CityPlayback playback;
    CityCameraWorld camera;
    bool payphoneLocked = false;
    static std::shared_ptr<const RetailVisibilityFrustum> view(std::array<float, 3> eye, std::array<float, 3> target)
    {
        RetailVisibilityCamera c;
        c.position = eye;
        c.target = target;
        c.aspect = float(tapScreen().width) / float(tapScreen().height);
        return std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum(c));
    }
    TapLockFixture(const std::vector<std::pair<std::string, std::array<float, 3>>>& bodies)
    {
        factions.init();
        const auto record = [](int32_t category, uint32_t flags4, int32_t faction) {
            auto value = meleeTestRecord(flags4, 0);
            value.fields[0] = category;
            value.fields[4] = faction;
            return value;
        };
        opening.actors.front().npcRecord = record(6, 0x244, 2);
        for (const auto& [name, value] : {std::pair{"Loco_01", record(6, 0x244, 2)}, std::pair{"Juan_00", record(6, 0x240, 1)}}) {
            auto& actor = opening.actors.emplace_back(opening.actors.front());
            actor.name = name;
            actor.npcRecord = value;
            actor.npcFaction = value.fields[4];
        }
        camera.random = &random;
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, -100, 90};
        playback.player = CityPlayerPose{{0, 0, 0}, 0};
        playback.viewFrustum = view({0, 500, 300}, {0, -100, 90});
        for (const auto& [name, position] : bodies)
            playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, 0}, true}, false);
        cityCameraLoad(camera, scene(), false);
    }
    CityCameraScene scene() { return {opening, terrain, playback, payphoneLocked}; }
    // The device-screen point a world point projects to through the frustum (CMatrix4 row-vector transform, the
    // inverse of getRayFromScreenCoordinates' dx / dy).
    std::array<int16_t, 2> screen(std::array<float, 3> p) const
    {
        const auto& m = playback.viewFrustum->viewProjection;
        const float x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        const float y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        const float w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
        const float hw = tapScreen().halfWidth(), hh = tapScreen().halfHeight();
        return {static_cast<int16_t>(std::lround(hw + hw * x / w)), static_cast<int16_t>(std::lround(hh - hh * y / w))};
    }
    std::array<int16_t, 2> body(const std::string& name) const
    {
        const auto& p = playback.locoOpponents.at(name).pose.position;
        return screen({p[0], p[1], p[2] + 90});
    }
    // One camera touch at `point`, `ms` long, released at `time`; a tap runs cityCameraTap.
    std::pair<RetailCameraReleaseAction, CityCameraTap> touch(std::array<int16_t, 2> point, uint32_t time, uint32_t ms = 0)
    {
        cityCameraTouch(camera, {}, time - ms, false, false, point);
        const auto action = cityCameraRelease(camera, scene(), time, false, false, 0);
        CityCameraTap tap;
        if (action == RetailCameraReleaseAction::tap) tap = cityCameraTap(camera, scene(), 0, nullptr);
        return {action, tap};
    }
};

// OG-453: the player's punch is Character::punch 0x2f710d in full (retailCharacterPunch over the player's Character,
// from PlayerTest::attack 0x305a1d's melee tail). It runs only from 89 or the idle 165, picks its clip from that
// animation (the idle: s_fistsCombatSequence[0] 144, +224 = +228 = 1; 89: [+224], reset to 1 when +224 == +228),
// draws lrand48() % 3 (0x2f716c) for the swing sound (0: 145, 1: 146, 2: 154; 0x2f71a8 / 0x2f72a0 / 0x2f721e) and
// only then tests its target (0x2f71b4) and calls Character::punched with the clip. The first press (more than 500 ms
// after the last release: CControlManager unknown45) goes to the idle first (Character::goToIdle 0x2f1cfd).
// The lrand48 draws that take a fresh default stream to `state` (-1: none within `limit`).
int drawsTo(std::uint64_t state, int limit = 16)
{
    RetailRandom48 reference;
    for (int draws = 0; draws <= limit; ++draws) {
        if (reference.state() == state) return draws;
        reference.lrand48();
    }
    return -1;
}

int32_t swingSound(int32_t draw)
{
    static constexpr int32_t ids[] = {145, 146, 154};
    return ids[draw % 3];
}

// The payphone attacker as the player's victim, with its AI off (its ActorAttack names no Player), so that only the
// player's attack and the victim's Character::punched draw. Each is about 80 KB (CityOpening): the tests hold them on
// the heap, since a dozen in one frame overflow the Debug build's 1 MB stack.
struct PunchFixture {
    RetailRandom48 random;
    CityOpening opening = meleeTestOpening(0);
    CityTerrain terrain = flatTerrain();
    CityPlayback fighter;
    bool locked;
    explicit PunchFixture(bool target, uint32_t flags4 = 0x244, std::array<float, 3> at = {0, 80, 0}) : locked(target)
    {
        opening.actors.front().npcRecord = meleeTestRecord(flags4);
        fighter.random48 = &random;
        fighter.player = CityPlayerPose{{0, 0, 0}, 0};
        fighter.payphonePursuer = CityPlayerPose{at, 0};
        fighter.payphoneAttack = CityActorAttack{"Loco_00", "Juan_00"};
        fighter.payphoneMelee.flags4 = flags4;
        // Standing (civil_man_idle 36, looped): at -1 Character::isDown holds and PlayerTest::attack would kick.
        fighter.payphoneMelee.clock.animation = 36;
        fighter.payphoneMelee.clock.loop = true;
    }
    // OG-457: the buffered press's acquireTarget (the caller's acquirePayphoneLock), empty for none.
    std::function<bool()> acquire;
    void frame(bool pressed, bool released, bool stick)
    {
        fighter.punchPayphoneOpponent(opening, terrain, 0, pressed, locked, released, stick, acquire);
    }
    void press() { frame(true, false, false); }
    void release() { frame(false, true, false); }
    void stick() { frame(false, false, true); } // OG-457: a stick move (EvStickMove, magnitude above 0)
    void advance(int ms)
    {
        for (int time = 0; time < ms; time += 10) {
            fighter.punchPayphoneOpponent(opening, terrain, 10, false, locked, false, false, acquire);
            fighter.updateLocoFight(opening, terrain, 10);
        }
    }
    int32_t clip() const { return fighter.playerCombat.clock.animation; }
    // OG-457: a clip on the player's clock from its start (the synthetic interval of meleeTestClip: rate 1).
    void playerClip(int32_t animation, int32_t durationMs, bool loop = false)
    {
        auto& clock = fighter.playerCombat.clock;
        clock.animation = animation;
        clock.startMs = 0;
        clock.endMs = durationMs;
        clock.cursor = 0;
        clock.rate = 1;
        clock.loop = loop;
    }
};

} // namespace

// OG-495: ScriptManager::setState's PlayerTest callees on the city player's Character clock: State0's vt+0x98
// setNextAnimation(-1) 0x2f1f35 (+0xf4 unless +0xec has 0x800) and State1's Character::goToIdle 0x2f1cfd (unless
// +124 is the idle 165, which the clock shows as -1, setAnimation(165)); and GS3DStuff::forceDespawn's +4 & 0x490 test
// of a script-enabled Character.
void verifyFailureCinematicPlayerCallees()
{
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        auto& combat = f.fighter.playerCombat;
        combat.clock.nextAnimation = 77;
        combat.movementFlags |= 0x800u;
        f.fighter.playerSetNextAnimation(-1);
        require(combat.clock.nextAnimation == 77, "setNextAnimation stored +0xf4 through +0xec 0x800.");
        combat.movementFlags &= ~0x800u;
        f.fighter.playerSetNextAnimation(-1);
        require(combat.clock.nextAnimation == -1, "setNextAnimation(-1) did not store +0xf4.");
    }
    {
        // At the idle (the clock's -1): isCurrentAnimation(165) holds, so no setAnimation (its accepted change would
        // store +0xf4 = -1).
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        auto& clock = f.fighter.playerCombat.clock;
        require(clock.animation == -1, "The player fixture does not start at the idle.");
        clock.nextAnimation = 77;
        require(f.fighter.playerGoToIdle(f.opening, f.terrain) && clock.animation == -1 && clock.nextAnimation == 77,
                "goToIdle at the idle 165 ran setAnimation.");
    }
    {
        // From the combat idle 89 (a lock's goToCombatIdle): setAnimation(165), the clock's -1.
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.fighter.playerGoToCombatIdle(f.opening, f.terrain);
        require(f.clip() == 89, "The combat idle fixture is not at 89.");
        require(f.fighter.playerGoToIdle(f.opening, f.terrain) && f.clip() == -1,
                "goToIdle from the combat idle 89 did not select the idle 165.");
        // +0xec 0x800 refuses setAnimation 0x2f1d91.
        f.fighter.playerGoToCombatIdle(f.opening, f.terrain);
        f.fighter.playerCombat.movementFlags |= 0x800u;
        require(f.fighter.playerGoToIdle(f.opening, f.terrain) && f.clip() == 89,
                "goToIdle changed the animation through +0xec 0x800.");
        // Without the payphone route there is no MeleeNpc for the player's clock: reported, nothing done.
        f.opening.payphone.reset();
        require(!f.fighter.playerGoToIdle(f.opening, f.terrain), "goToIdle without the payphone route reported a run.");
    }
    // LevelObject::Load's record word, LevelObject::enable (&= ~0x400, |= 3), Character::init (&= ~0x10), Release.
    require(!cityScriptCharacterForceDespawned(0x244, false) && cityScriptCharacterForceDespawned(0x244, true),
            "forceDespawn's +4 & 0x490 test missed Release's 0x400 or took an unreleased fight NPC.");
    require(cityScriptCharacterForceDespawned(0x2c4, false), "forceDespawn's test missed a record's 0x80.");
    require(!cityScriptCharacterForceDespawned(0x254, false) && !cityScriptCharacterForceDespawned(0x644, false),
            "forceDespawn's test kept a record 0x10 (Character::init clears it) or 0x400 (LevelObject::enable clears it).");
}

// OG-447: the player's lock and punch in a fight. The punch press is PlayerTest::attack 0x305a1d: acquireTarget
// 0x3035d1 first (no target: PlayerTest::getAttackableTarget 0x303315, the ported retailPlayerGetAttackableTarget,
// becomes the lock), then the punch, whose contact passes Character::punch 0x2f710d's target filter
// (retailCharacterPunchTarget). The lock press is PlayerTest::toggleLock 0x301359: it lets a target go and takes none.
// Each case runs in its own lambda (its own Debug frame).
void verifyPlayerLock()
{
    const auto terrain = armedTestTerrain();
    RetailRandom48 random;
    RetailFactions factions;
    factions.init();
    // CameraManager's camera SViewFrustum (LevelObject::isVisibleOnScreen 0x31696d).
    const auto view = [](std::array<float, 3> eye, std::array<float, 3> target) {
        RetailVisibilityCamera camera;
        camera.position = eye;
        camera.target = target;
        camera.aspect = 1.5f;
        return std::make_shared<const RetailVisibilityFrustum>(retailVisibilityFrustum(camera));
    };
    // Behind the player (who faces -Y from the origin), looking past it: every body near it is on screen.
    const auto behind = view({0, 500, 300}, {0, -100, 90});
    const auto record = [](int32_t category, uint32_t flags4, int32_t faction) {
        auto value = meleeTestRecord(flags4, 0);
        value.fields[0] = category;
        value.fields[4] = faction;
        return value;
    };
    // Loco_00 / Loco_01 (faction 2, +4 0x244), Juan_00 (faction 1, +4 0x240: the script 27 allies' word).
    const auto fightOpening = [&]() {
        auto opening = armedTestOpening(0);
        opening.actors.front().npcRecord = record(6, 0x244, 2);
        for (const auto& [name, value] : {std::pair{"Loco_01", record(6, 0x244, 2)}, std::pair{"Juan_00", record(6, 0x240, 1)}}) {
            auto& actor = opening.actors.emplace_back(opening.actors.front());
            actor.name = name;
            actor.npcRecord = value;
            actor.npcFaction = value.fields[4];
        }
        return opening;
    };
    const auto prepare = [&](CityPlayback& playback, const CityOpening& opening,
                             const std::vector<std::pair<std::string, std::array<float, 3>>>& bodies) {
        playback.random48 = &random;
        playback.factions = &factions;
        playback.cameraPosition = std::array<float, 3>{0, 500, 300};
        playback.cameraLookAt = std::array<float, 3>{0, -100, 90};
        playback.player = CityPlayerPose{{0, 0, 0}, 0}; // front (0, -1, 0)
        playback.viewFrustum = behind;
        for (const auto& [name, position] : bodies)
            playback.spawnFightOpponent(opening, terrain, {0, name, position, {0, 0, 0}, true}, false);
    };
    // Scoring: (front . direction) * (1 - d2 / range2) (* 0.6 for NPC +428 1), not the nearest; with Fists only
    // within twice the range (2 * 150 cm).
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -250, 0}}, {"Loco_01", {0, 120, 0}}});
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "PlayerTest::getAttackableTarget took the nearer Loco behind the player over the one ahead "
                "(front . direction scoring).");
        playback.locoOpponents.at("Loco_00").pose.position = {0, -301, 0};
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "PlayerTest::getAttackableTarget took a Loco beyond twice the Fists range.");
        playback.locoOpponents.at("Loco_00").pose.position = {0, -100, 0};
        playback.locoOpponents.at("Loco_01").pose.position = {0, -200, 0};
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "PlayerTest::getAttackableTarget did not prefer the nearer Loco ahead (1 - d2 / range2).");
    }();
    [&] {
        auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -200, 0}}});
        // Loco_00: NPC +428 1 (0.6), set after its Enable (an AIManager controller for +428 1 is not ported here).
        opening.actors.front().npcRecord->fields[0] = 1;
        // 0.6 * (1 - 10000 / 90000) = 0.533 < 1 - 40000 / 90000 = 0.556.
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "PlayerTest::getAttackableTarget did not weigh an NPC +428 1 by 0.6.");
    }();
    // On screen: an NPC outside the camera's frustum is no candidate; no frustum is refused.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {-200, -100, 0}}});
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "PlayerTest::getAttackableTarget did not take the best Loco on screen.");
        playback.viewFrustum = view({-200, 0, 150}, {-200, -100, 90}); // sees Loco_01 only
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "PlayerTest::getAttackableTarget took a Loco off screen (LevelObject::isVisibleOnScreen).");
        playback.viewFrustum = view({0, -500, 300}, {0, -1500, 90}); // looks away from both
        require(!playback.playerAttackableTarget(opening, terrain),
                "PlayerTest::getAttackableTarget took a Loco with none on screen.");
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(!playback.locoLockTarget && playback.locoOpponents.at("Loco_00").health == 100,
                "The punch press locked or hurt a Loco off screen.");
        playback.viewFrustum.reset();
        bool refused = false;
        try {
            playback.playerAttackableTarget(opening, terrain);
        } catch (const std::logic_error&) {
            refused = true;
        }
        require(refused, "PlayerTest::getAttackableTarget ran without a camera view frustum.");
    }();
    // Hostility: with a gun only an NPC hostile to the player (NPC::isHostileTo: +356 0x40 and the player as +260
    // or an enemy faction) is a candidate, at any distance; with Fists (0x30333c) any targetable NPC within twice the
    // range. The ally (+4 0x240) is never one: NPC::isTargetable 0x3011e5 needs +4 bit 2.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -1500, 0}}, {"Juan_00", {0, -50, 0}}});
        auto& far = playback.locoOpponents.at("Loco_01");
        far.melee.flags356 |= 0x40u;
        far.melee.target = "Player";
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_00"),
                "With Fists PlayerTest::getAttackableTarget did not take the nearest targetable NPC ahead, hostile "
                "or not (0x30333c), or took the ally.");
        playback.playerCombat.weapon = {1, 8}; // the Beretta (range 2000)
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Loco_01"),
                "With a gun PlayerTest::getAttackableTarget took an NPC not hostile to the player (0x3033a2).");
        far.melee.flags356 &= ~0x40u;
        require(!playback.playerAttackableTarget(opening, terrain),
                "With a gun PlayerTest::getAttackableTarget took an NPC that is not attacking (NPC::isHostileTo).");
        playback.playerCombat.weapon = {};
        playback.locoOpponents.at("Loco_00").health = 0;
        require(!playback.playerAttackableTarget(opening, terrain),
                "PlayerTest::getAttackableTarget took the ally (+4 0x240) or a dead Loco.");
        // NPC::tagForKill sets +4 bit 2, so a tagged body without it in its record becomes targetable (OG-447 review).
        playback.locoOpponents.at("Juan_00").taggedForKill = true;
        require(playback.playerAttackableTarget(opening, terrain) == std::optional<std::string>("Juan_00"),
                "PlayerTest::getAttackableTarget did not take an NPC tagged for kill (NPC::tagForKill's +4 bit 2).");
    }();
    // The lock button takes no target and lets one go; the punch press takes one, which holds (no switching) until
    // the button, its death or a near-vertical direction lets it go (PlayerTest::Update).
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -280, 0}}});
        std::vector<int32_t> playerEvents; // OG-499: PlayerTest::onObjectKilled's EvPlayer(22) on a dead target
        playback.playerEvent = [&](int32_t state) { playerEvents.push_back(state); };
        playback.punchLocoOpponent(opening, terrain, 0, false, true);
        require(!playback.locoLockTarget, "The lock button took a target (PlayerTest::toggleLock takes none).");
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00") &&
                    playback.locoOpponents.at("Loco_00").health == 88,
                "The punch press did not lock the best Loco and punch it in the same press.");
        playback.locoOpponents.at("Loco_00").pose.position = {0, -290, 0};
        playback.locoOpponents.at("Loco_01").pose.position = {0, -60, 0};
        playback.playerCombat.clock = {}; // OG-453: the punch clip over (the idle)
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "The punch press switched the lock (acquireTarget returns while Character +260 is set).");
        playback.punchLocoOpponent(opening, terrain, 0, false, true);
        require(!playback.locoLockTarget, "The lock button did not let the target go (_SetTarget(0, true)).");
        playback.playerCombat.clock = {}; // OG-453: the punch clip over (the idle)
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_01"),
                "The punch press after a release did not take the best Loco.");
        playback.locoOpponents.at("Loco_01").health = 0;
        // OG-507: the attack path leaves the dead lock; PlayerTest::Update's lock block (updatePlayerLock) lets it go.
        bool noPayphoneLock = false;
        const auto frame = [&] {
            playback.updatePlayerLock(opening, noPayphoneLock);
            playback.punchLocoOpponent(opening, terrain, 16, false, false);
        };
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_01") && playback.playerLockKills == 0,
                "The attack path ran PlayerTest::Update's lock block (OG-507: updatePlayerLock runs it once a frame).");
        playback.updatePlayerLock(opening, noPayphoneLock);
        require(!playback.locoLockTarget && playerEvents == std::vector<int32_t>{1} && playback.playerLockKills == 1,
                "A dead target kept the lock, or PlayerTest::Update did not run onObjectKilled (EvPlayer(22, 1)) "
                "first.");
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 200}; // 76 degrees above the horizontal
        frame();
        require(!playback.locoLockTarget, "A near-vertical target kept the lock (|n . Z| > cos 15 degrees).");
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 150}; // 72 degrees: kept
        frame();
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A target under the vertical limit lost the lock.");
        // The driving path (Character +0xec 0x800, 0x304f92) skips the lock block: a seated player keeps it.
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 200};
        playback.vehicle = CityVehiclePose{};
        playback.vehicle->occupied = true;
        playback.updatePlayerLock(opening, noPayphoneLock);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "The lock block ran in an occupied car (PlayerTest::Update's driving path skips it).");
        playback.vehicle.reset();
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 150};
        playback.locoOpponents.at("Loco_00").disabled = true; // LevelObject::disable: its scene node is hidden
        frame();
        require(!playback.locoLockTarget && playback.playerLockKills == 1,
                "A hidden (disabled) target kept the lock, or ran onObjectKilled (PlayerTest::Update).");
    }();
    // OG-507: a fight NPC that died in the list-0 walk (an ally's punch) is let go by the frame's lock block before the
    // presses (the original: walk, PlayerTest::Update's block, then the next frame's event-pump presses), so the press
    // of that frame acquires another target, and the lock button finds no lock to drop.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -200, 0}}});
        std::vector<int32_t> playerEvents;
        playback.playerEvent = [&](int32_t state) { playerEvents.push_back(state); };
        bool noPayphoneLock = false;
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").health = 0;
        playback.updatePlayerLock(opening, noPayphoneLock);
        playback.punchLocoOpponent(opening, terrain, 16, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_01") &&
                    playerEvents == std::vector<int32_t>{1} && playback.playerLockKills == 1,
                "The frame's press did not follow the lock block's release (onObjectKilled) of the dead target.");
    }();
    // OG-507: scripts 25..28 fight through punchPayphoneOpponent (no payphone attacker, the fight Characters as
    // locoLockTarget). PlayerTest::Update's lock block runs there too: the dead lock goes (onObjectKilled first), so
    // the next press's acquireTarget takes another fight Character. Before OG-507 the dead Loco stayed locked.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Loco_00", {0, -100, 0}}, {"Loco_01", {0, -200, 0}}});
        std::vector<int32_t> playerEvents;
        playback.playerEvent = [&](int32_t state) { playerEvents.push_back(state); };
        bool payphoneLocked = false;
        const auto frame = [&](bool pressed) {
            playback.updatePlayerLock(opening, payphoneLocked);
            playback.punchPayphoneOpponent(opening, terrain, 16, pressed, payphoneLocked);
        };
        frame(true);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00") && !payphoneLocked,
                "The payphone path's press did not lock the best fight Character.");
        playback.locoOpponents.at("Loco_00").health = 0;
        playback.playerCombat.clock = {}; // the punch clip over (the idle)
        frame(false);
        require(!playback.locoLockTarget && playerEvents == std::vector<int32_t>{1} && playback.playerLockKills == 1,
                "The payphone path kept a dead lock, or ran no onObjectKilled (PlayerTest::Update's lock block).");
        frame(true);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_01"),
                "The payphone path's press after the dead lock went took no other fight Character.");
    }();
    // OG-507: the payphone attacker as PlayerTest +0x108 (the caller's payphoneTargetLocked). After ActorAttack it is a
    // Character: alive and in view it is kept; hidden (disabled) it goes without onObjectKilled; dead it gets
    // onObjectKilled (its NPC +428 and +4: +428 6 without bit 7, EvPlayer(22, 1)) and goes. Before ActorAttack, the
    // WaitForLock placement: kept while visible, let go hidden or near-vertical. Nothing in an occupied car.
    [&] {
        auto fOwner = std::make_unique<PunchFixture>(true, 0x244, std::array<float, 3>{0, -80, 0});
        auto& f = *fOwner;
        std::vector<int32_t> playerEvents;
        f.fighter.playerEvent = [&](int32_t state) { playerEvents.push_back(state); };
        f.opening.actors.front().npcRecord->fields[0] = 6;
        bool locked = true;
        f.fighter.updatePlayerLock(f.opening, locked);
        require(locked && playerEvents.empty(), "The live payphone attacker lost the lock.");
        f.fighter.payphoneOpponentDisabled = true;
        f.fighter.updatePlayerLock(f.opening, locked);
        require(!locked && playerEvents.empty() && f.fighter.playerLockKills == 0,
                "The hidden payphone attacker kept the lock, or got onObjectKilled.");
        f.fighter.payphoneOpponentDisabled = false;
        locked = true;
        f.fighter.payphoneOpponentHealth = 0;
        f.fighter.vehicle = CityVehiclePose{};
        f.fighter.vehicle->occupied = true;
        f.fighter.updatePlayerLock(f.opening, locked);
        require(locked && playerEvents.empty(), "The payphone attacker's lock block ran in an occupied car.");
        f.fighter.vehicle.reset();
        f.fighter.updatePlayerLock(f.opening, locked);
        require(!locked && playerEvents == std::vector<int32_t>{1} && f.fighter.playerLockKills == 1,
                "The dead payphone attacker kept the lock, or got no onObjectKilled (EvPlayer(22, 1)).");
        f.fighter.updatePlayerLock(f.opening, locked);
        require(playerEvents.size() == 1, "onObjectKilled ran again after the payphone attacker's lock went.");
        // Before ActorAttack: WaitForLock's placement.
        f.fighter.payphoneAttack.reset();
        f.fighter.payphonePursuer.reset();
        f.fighter.payphoneOpponentHealth = 100;
        CityCinematicPlacement placement{};
        placement.actor = "Loco_00";
        placement.position = {0, -80, 0};
        placement.visible = true;
        locked = true;
        f.fighter.updatePlayerLock(f.opening, locked, &placement);
        require(locked, "The visible WaitForLock placement lost the lock.");
        placement.position = {0, -20, 200};
        f.fighter.updatePlayerLock(f.opening, locked, &placement);
        require(!locked, "A near-vertical WaitForLock placement kept the lock.");
        placement.position = {0, -80, 0};
        placement.visible = false;
        locked = true;
        f.fighter.updatePlayerLock(f.opening, locked, &placement);
        require(!locked, "A hidden WaitForLock placement kept the lock.");
        locked = true;
        f.fighter.updatePlayerLock(f.opening, locked);
        require(!locked && playerEvents.size() == 1, "A payphone lock with no attacker in the world was kept.");
    }();
    // The payphone (script 17 108 WaitForLock): before ActorAttack the attacker is its cinematic placement; the punch
    // press takes it once it is visible, on screen and within twice the Fists range (OG-447 review).
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {});
        CityCinematicPlacement placement{};
        placement.actor = "Loco_00";
        placement.position = {0, -150, 0};
        placement.visible = true;
        require(playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press did not lock the payphone attacker's placement on screen within range.");
        placement.position = {0, -301, 0};
        require(!playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press locked the payphone attacker beyond twice the Fists range.");
        placement.position = {0, -150, 0};
        playback.viewFrustum = view({0, -500, 300}, {0, -1500, 90}); // looks away from it
        require(!playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press locked the payphone attacker off screen.");
        playback.viewFrustum = behind;
        placement.visible = false;
        require(!playback.acquirePayphoneLock(opening, terrain, placement),
                "The punch press locked a hidden payphone placement.");
    }();
    // Character::punch 0x2f710d's filter on the player's punch: a locked ally (+4 0x240) takes nothing (no flinch,
    // sound, damage or NPC::notifyAttacked); a Loco (+4 0x244) flinches (84) and takes the Fists damage.
    [&] {
        const auto opening = fightOpening();
        CityPlayback playback;
        prepare(playback, opening, {{"Juan_00", {0, -80, 0}}});
        auto& juan = playback.locoOpponents.at("Juan_00");
        juan.attacking = false;
        // OG-453: standing (36): an enabled Character is at -1 (Character::enable), which Character::isDown takes as
        // down, and PlayerTest::attack kicks a downed target (Character::kick has no +4 filter).
        juan.melee.clock.animation = 36;
        juan.melee.clock.loop = true;
        playback.locoLockTarget = "Juan_00"; // a lock the original cannot take: the filter alone guards the punch
        playback.meleeSounds.clear();
        playback.punchLocoOpponent(opening, terrain, 0, true, false);
        require(playback.locoLockTarget == std::optional<std::string>("Juan_00") && playback.playerPunching(),
                "The player did not punch the locked ally.");
        // OG-453: only the swing sound (Character::punch 0x2f71a8, before the filter).
        require(juan.melee.clock.animation == 36 && juan.health == 100 && playback.meleeSounds.size() == 1 &&
                    !juan.melee.target,
                "The player's punch reached the ally (Character::punch needs +4 bit 2 for a non-player target).");
        CityPlayback loco;
        prepare(loco, opening, {{"Loco_00", {0, -80, 0}}});
        loco.locoOpponents.at("Loco_00").melee.clock.animation = 36;
        loco.locoOpponents.at("Loco_00").melee.clock.loop = true;
        loco.locoLockTarget = "Loco_00";
        loco.punchLocoOpponent(opening, terrain, 0, true, false);
        const auto& victim = loco.locoOpponents.at("Loco_00");
        require(victim.melee.clock.animation == 83 && victim.health == 88 && // OG-453: 144 from the idle
                    victim.melee.target == std::optional<std::string>("Player"),
                "The player's punch did not reach the Loco (Character::punched).");
    }();
    std::cout << "The player's lock: PlayerTest::getAttackableTarget's scoring, on-screen test, Fists / gun hostility "
                 "and NPC::isTargetable; acquired by the punch press, let go by the lock button; Character::punch's "
                 "filter keeps the player's punch off an ally.\n";
}

// OG-449: CameraManager::processTouchRelease 0x333095's on-foot tap: tappedTarget 0x332f95 casts
// getRayFromScreenCoordinates 0x282681 from the release point and takes getClickedTarget 0x332cf5's hit (on screen,
// +4 bit 2, alive); it becomes the player's target, the same target tapped again or a miss lets it go. A drag
// (more than 499 ms) locks nothing. Each case runs in its own lambda (its own Debug frame).
void verifyCameraTapLock()
{
    // getRayFromScreenCoordinates: the screen centre looks down the camera axis; a point's ray ends where it projects.
    [] {
        TapLockFixture f({});
        const auto& frustum = *f.playback.viewFrustum;
        const int sw = tapScreen().width, sh = tapScreen().height;
        const auto centre = retailVisibilityRayFromScreen(frustum, sw / 2, sh / 2, sw, sh);
        require(centre[0] == std::array<float, 3>{0, 500, 300}, "getRayFromScreenCoordinates did not start at the camera.");
        const auto along = retailSceneNormalizeVector(
            {centre[1][0] - centre[0][0], centre[1][1] - centre[0][1], centre[1][2] - centre[0][2]});
        const auto axis = retailSceneNormalizeVector({0, -600, -210});
        require(along[0] * axis[0] + along[1] * axis[1] + along[2] * axis[2] > 0.9999f,
                "getRayFromScreenCoordinates' screen centre is not the camera axis.");
        for (const auto& [x, y] : {std::pair{0, 0}, std::pair{sw, 0}, std::pair{100, 300}}) {
            const auto ray = retailVisibilityRayFromScreen(frustum, x, y, sw, sh);
            const auto back = f.screen(ray[1]);
            require(std::abs(back[0] - x) <= 1 && std::abs(back[1] - y) <= 1,
                    "getRayFromScreenCoordinates' far point does not project back to its screen point "
                    "(farLeftUp + leftToRight * dx + upToDown * dy).");
        }
        const auto left = retailVisibilityRayFromScreen(frustum, 0, sh / 2, sw, sh);
        require(left[1][0] > 0, "getRayFromScreenCoordinates' left edge is not the camera's left (+X seen from +Y).");
    }();
    // A tap on a Loco locks it; the same tap again lets it go; a tap on the other Loco switches; a miss lets go.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}, {"Loco_01", {-90, -200, 0}}});
        auto [action, tap] = f.touch(f.body("Loco_00"), 10000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::locked &&
                    tap.target == std::optional<std::string>("Loco_00") &&
                    f.playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A tap on a Loco did not lock it (tappedTarget -> PlayerTest::_SetTarget(hit, true)).");
        cityCameraTrackTarget(f.camera, f.scene(), 0);
        require(f.camera.manager.mode == 1, "The tap lock did not enter the lock camera (mode 1).");
        std::tie(action, tap) = f.touch(f.body("Loco_00"), 11000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::released &&
                    !f.playback.locoLockTarget && f.camera.manager.mode == 0,
                "A tap on the locked Loco did not let it go (_SetTarget(0, true)).");
        f.touch(f.body("Loco_00"), 12000);
        std::tie(action, tap) = f.touch(f.body("Loco_01"), 13000);
        require(tap.action == CityCameraTapAction::locked && f.playback.locoLockTarget == std::optional<std::string>("Loco_01"),
                "A tap on another Loco did not take it as the target.");
        std::tie(action, tap) = f.touch({470, 10}, 14000);
        require(tap.action == CityCameraTapAction::released && !f.playback.locoLockTarget,
                "A tap on nothing did not let the target go (0x3331f8).");
        std::tie(action, tap) = f.touch({470, 10}, 15000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::none,
                "A tap on nothing with no target did something.");
        // Two taps within 499 ms: the second is processTouchRelease's double tap, which lets the target go.
        f.touch(f.body("Loco_00"), 16000);
        std::tie(action, tap) = f.touch(f.body("Loco_00"), 16300);
        require(action == RetailCameraReleaseAction::doubleTap && !f.playback.locoLockTarget,
                "A double tap did not let the tapped target go.");
    }();
    // A drag (held more than 499 ms) is no tap: nothing is locked.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        const auto [action, tap] = f.touch(f.body("Loco_00"), 20000, 600);
        require(action == RetailCameraReleaseAction::drag && tap.action == CityCameraTapAction::none &&
                    !f.playback.locoLockTarget,
                "A drag release locked the Loco under it.");
        const auto [held, heldTap] = f.touch(f.body("Loco_00"), 22000, 499);
        require(held == RetailCameraReleaseAction::tap && heldTap.action == CityCameraTapAction::locked,
                "A 499 ms touch was not a tap (processTouchRelease: more than 499 ms is a drag).");
    }();
    // The ally (+4 0x240, no bit 2), a dead Loco and a Loco off screen are ignored.
    [] {
        TapLockFixture f({{"Juan_00", {60, -150, 0}}, {"Loco_00", {-90, -200, 0}}});
        auto [action, tap] = f.touch(f.body("Juan_00"), 30000);
        require(action == RetailCameraReleaseAction::tap && tap.action == CityCameraTapAction::none &&
                    !f.playback.locoLockTarget,
                "A tap on the ally locked it (getClickedTarget needs +4 bit 2).");
        f.playback.locoOpponents.at("Juan_00").taggedForKill = true; // NPC::tagForKill sets bit 2
        std::tie(action, tap) = f.touch(f.body("Juan_00"), 31000);
        require(f.playback.locoLockTarget == std::optional<std::string>("Juan_00"),
                "A tap on an NPC tagged for kill did not lock it (+4 bit 2).");
        f.touch(f.body("Juan_00"), 32000);
        const auto point = f.body("Loco_00");
        f.playback.locoOpponents.at("Loco_00").health = 0;
        std::tie(action, tap) = f.touch(point, 33000);
        require(tap.action == CityCameraTapAction::none && !f.playback.locoLockTarget, "A tap locked a dead Loco.");
        f.playback.locoOpponents.at("Loco_00").health = 100;
        const auto ray = retailVisibilityRayFromScreen(*f.playback.viewFrustum, point[0], point[1], tapScreen().width,
                                                       tapScreen().height);
        require(f.playback.tappedTarget(f.opening, ray, 0) == std::optional<std::string>("Loco_00"),
                "tappedTarget missed the Loco under the point.");
        f.playback.viewFrustum = TapLockFixture::view({0, -500, 300}, {0, -1500, 90}); // looks away from it
        require(!f.playback.tappedTarget(f.opening, ray, 0),
                "tappedTarget took a Loco off screen (LevelObject::isVisibleOnScreen).");
    }();
    // The payphone attacker's placement (script 17, before ActorAttack) is a tap candidate; its lock is the caller's.
    [] {
        TapLockFixture f({});
        CityCinematicPlacement placement{};
        placement.actor = "Loco_00";
        placement.position = {0, -250, 0};
        placement.visible = true;
        const auto point = f.screen({0, -250, 90});
        cityCameraTouch(f.camera, {}, 40000, false, false, point);
        require(cityCameraRelease(f.camera, f.scene(), 40000, false, false, 0) == RetailCameraReleaseAction::tap,
                "The payphone tap was no tap.");
        const auto tap = cityCameraTap(f.camera, f.scene(), 0, &placement);
        require(tap.action == CityCameraTapAction::locked && tap.target == std::optional<std::string>("Loco_00") &&
                    !f.playback.locoLockTarget,
                "A tap on the payphone attacker's placement did not lock it.");
        f.payphoneLocked = true;
        cityCameraTouch(f.camera, {}, 41000, false, false, point);
        cityCameraRelease(f.camera, f.scene(), 41000, false, false, 0);
        require(cityCameraTap(f.camera, f.scene(), 0, &placement).action == CityCameraTapAction::released,
                "A tap on the locked payphone attacker did not let it go.");
    }();
    // In a car (mode 2) the tap has no production Lock: nothing is locked.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        f.camera.manager.mode = 2;
        cityCameraTouch(f.camera, {}, 50000, false, false, f.body("Loco_00"));
        cityCameraRelease(f.camera, f.scene(), 50000, false, false, 0);
        require(cityCameraTap(f.camera, f.scene(), 0, nullptr).action == CityCameraTapAction::none &&
                    !f.playback.locoLockTarget,
                "A tap in a car took a player target.");
    }();
    std::cout << "The camera tap lock: getRayFromScreenCoordinates from the release point, getClickedTarget's "
                 "on-screen / +4 bit 2 / alive tests; a tap locks, the same tap or a miss releases, a drag or an ally "
                 "tap does nothing.\n";
}

// OG-451: with no lock the player's punch hits nothing (Character::punch 0x2f71b4: +260 NULL lands on no body), and
// still swings (its clip, lrand48 and sound come before the target test). There is no nearest-opponent stand-in.
void verifyNoLockPunch()
{
    [] {
        TapLockFixture f({{"Loco_00", {0, -80, 0}}});
        f.playback.viewFrustum = TapLockFixture::view({0, -500, 300}, {0, -1500, 90}); // the Loco is off screen
        f.playback.player->yaw = 90;
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, true, false);
        const auto& loco = f.playback.locoOpponents.at("Loco_00");
        require(!f.playback.locoLockTarget && f.playback.playerPunching() && loco.health == 100 &&
                    loco.melee.clock.animation == -1 && !loco.melee.target && f.playback.player->yaw == 90,
                "The punch with no lock reached, faced or locked the Loco in reach (Character::punch +260 NULL).");
    }();
    [] {
        // No opponent at all, then only the ally: the press still swings (no stand-in target gates it).
        TapLockFixture f({});
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, true, false);
        require(f.playback.playerPunching() && !f.playback.locoLockTarget,
                "The punch press with no target did not swing.");
        f.playback.punchLocoOpponent(f.opening, f.terrain, 16, false, false);
        f.playback.updateLocoFight(f.opening, f.terrain, 16);
        require(f.playback.playerPunching() && f.playback.playerCombat.clock.cursor > 0,
                "The swing with no target was cut short.");
        TapLockFixture ally({{"Juan_00", {0, -80, 0}}});
        ally.playback.punchLocoOpponent(ally.opening, ally.terrain, 0, true, false);
        const auto& juan = ally.playback.locoOpponents.at("Juan_00");
        require(ally.playback.playerPunching() && !ally.playback.locoLockTarget && juan.health == 100 &&
                    juan.melee.clock.animation == -1,
                "The punch with only the ally near locked or reached it.");
    }();
    [] {
        // OG-454: the payphone fight with no lock (punchPayphoneOpponent's `locked` false): the attacker in reach after
        // its ActorAttack is no target (PlayerTest::attack's acquireTarget finds no list-0 fight Character), so the
        // punch swings and neither faces, flinches, hurts nor locks it.
        TapLockFixture f({});
        auto& p = f.playback;
        p.payphonePursuer = CityPlayerPose{{0, -80, 0}, 0};
        p.payphoneAttack = CityActorAttack{"Loco_00", "Juan_00"}; // its AI names no Player: only the punch acts
        p.payphoneMelee.flags4 = 0x244;
        p.payphoneMelee.clock.animation = 36;
        p.payphoneMelee.clock.loop = true;
        p.payphoneOpponentHealth = 100;
        p.player->yaw = 90;
        p.punchPayphoneOpponent(f.opening, f.terrain, 0, true, false);
        require(p.playerPunching() && !p.playerCombat.target && p.payphoneOpponentHealth == 100 &&
                    p.payphoneMelee.clock.animation == 36 && p.player->yaw == 90 && !p.locoLockTarget,
                "The payphone punch with no lock reached, faced or targeted the attacker in reach.");
        // The same press with the lock lands on it (the case above differs only in the lock).
        TapLockFixture g({});
        auto& q = g.playback;
        q.payphonePursuer = CityPlayerPose{{0, -80, 0}, 0};
        q.payphoneAttack = CityActorAttack{"Loco_00", "Juan_00"};
        q.payphoneMelee.flags4 = 0x244;
        q.payphoneMelee.clock.animation = 36;
        q.payphoneMelee.clock.loop = true;
        q.payphoneOpponentHealth = 100;
        q.player->yaw = 90;
        q.punchPayphoneOpponent(g.opening, g.terrain, 0, true, true);
        require(q.playerCombat.target == std::optional<std::string>("Loco_00") && q.payphoneOpponentHealth < 100 &&
                    q.player->yaw != 90,
                "The payphone punch with the lock did not land on the attacker.");
    }();
    std::cout << "The player's punch with no lock swings and hits nothing.\n";
}

// OG-454: the camera finger over frames (cityCameraFingerFrameStart / cityCameraFingerFrame): every camera touch
// carries one sequence; a touch begun before a frame whose camera took none (a caption, a menu, a cinematic) is
// dropped, the right button's taps and drags included; the left touch is processTouch in each frame it is down (its
// drag turns the camera) and processTouchRelease after it, which decides drag, double tap or tap.
namespace {
struct FingerRig {
    TapLockFixture& f;
    CityCameraFinger finger;
    uint32_t touches = 0; // the touches begun so far (Win32TouchInput::cameraTouchSequence)
    void frame(const CityCameraFingerInput& input, bool blocked = false)
    {
        cityCameraFingerFrameStart(finger, touches);
        cityCameraFingerFrame(f.camera, finger, input, f.opening, f.terrain, f.playback, f.payphoneLocked, nullptr,
                              false, blocked, 0);
    }
    static CityCameraFingerInput at(uint32_t nowMs)
    {
        CityCameraFingerInput input;
        input.nowMs = nowMs;
        return input;
    }
    static CityCameraFingerInput drag(uint32_t nowMs, std::array<float, 2> by, uint32_t sequence)
    {
        auto input = at(nowMs);
        input.drag = by;
        input.dragSequence = sequence;
        return input;
    }
    static CityCameraFingerInput tap(uint32_t nowMs, uint32_t sequence)
    {
        auto input = at(nowMs);
        input.taps.push_back({nowMs, sequence});
        return input;
    }
    static CityCameraFingerInput hold(uint32_t nowMs, uint32_t sequence, std::array<int16_t, 2> point,
                                      std::array<int32_t, 2> by = {})
    {
        auto input = at(nowMs);
        input.hold = CityCameraFingerHold{sequence, point, by};
        return input;
    }
    static CityCameraFingerInput released(uint32_t nowMs, uint32_t sequence, uint32_t touchMs,
                                          std::array<int16_t, 2> point, std::array<int32_t, 2> net = {})
    {
        auto input = at(nowMs);
        input.releases.push_back({touchMs, nowMs, point, net, sequence});
        return input;
    }
};
}

void verifyCameraFinger()
{
    // The right drag: processTouch per frame (it turns the camera), released at the first still frame. A drag whose
    // touch began before a caption frame is dropped, and under the caption no drag reaches the camera.
    [] {
        TapLockFixture f({});
        FingerRig r{f};
        auto& manager = f.camera.manager;
        r.touches = 1;
        r.frame(FingerRig::drag(1000, {30, 0}, 1));
        require(manager.touch == 1000 && manager.dragX == 30 && manager.follow.yawRate != 0 && r.finger.dragHeld,
                "An open frame's right drag did not reach processTouch.");
        r.frame(FingerRig::at(1100));
        require(manager.touch == 0 && manager.released && !r.finger.dragHeld,
                "The still frame after a right drag did not release it (processTouchRelease: a drag).");
        r.touches = 2;
        r.frame(FingerRig::drag(2000, {30, 0}, 2), true);
        require(manager.touch == 0 && !r.finger.dragHeld, "A right drag reached the camera under a caption.");
        r.frame(FingerRig::drag(2100, {30, 0}, 2));
        require(manager.touch == 0, "A right drag begun before a caption frame reached the camera after it.");
        r.touches = 3;
        r.frame(FingerRig::drag(2200, {10, 0}, 3));
        require(manager.touch == 2200 && manager.dragX == 10, "A right drag begun after the caption was dropped.");
    }();
    // The right taps: one begun before a closed frame is dropped (here it would have made a double tap, which lets the
    // tapped Loco go); a fresh one is taken.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        FingerRig r{f};
        f.touch(f.body("Loco_00"), 10000);
        require(f.playback.locoLockTarget == std::optional<std::string>("Loco_00"), "The fixture's tap did not lock.");
        r.touches = 1;
        r.frame(FingerRig::tap(20000, 1));
        require(f.camera.manager.lastTapTime == 20000 && f.playback.locoLockTarget,
                "An open frame's right tap did not reach processTouchRelease, or targeted (it has no point).");
        r.touches = 2;
        r.frame(FingerRig::at(20100), true);
        r.frame(FingerRig::tap(20200, 2));
        require(f.camera.manager.lastTapTime == 20000 && f.playback.locoLockTarget,
                "A right tap begun before a caption frame reached the camera (a double tap let the Loco go).");
        r.touches = 3;
        r.frame(FingerRig::tap(20300, 3));
        require(!f.playback.locoLockTarget, "A fresh right tap within 499 ms was no double tap.");
    }();
    // The left drag: processTouch with its point and displacement in each frame it is down (the camera turns), then
    // processTouchRelease, a drag: nothing is locked.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        FingerRig r{f};
        auto& manager = f.camera.manager;
        const auto point = f.body("Loco_00");
        r.touches = 1;
        r.frame(FingerRig::hold(1000, 1, point));
        require(manager.touch == 1000 && manager.touchPoint == std::array<int32_t, 2>{point[0], point[1]} &&
                    manager.follow.yawRate == 0 && r.finger.held == 1,
                "A held left touch did not reach processTouch with its point.");
        r.frame(FingerRig::hold(1050, 1, point, {30, 0}));
        require(manager.dragX == 30 && manager.follow.yawRate != 0, "The left drag did not turn the camera.");
        r.frame(FingerRig::released(1100, 1, 1000, point, {30, 0}));
        require(manager.touch == 0 && manager.released && !r.finger.held && !f.playback.locoLockTarget,
                "The left drag's release was not a drag, or it locked the Loco under it.");
    }();
    // A still left touch over frames is a tap at its release: it locks the Loco under its point.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        FingerRig r{f};
        const auto point = f.body("Loco_00");
        r.touches = 1;
        r.frame(FingerRig::hold(5000, 1, point));
        r.frame(FingerRig::hold(5050, 1, point));
        require(!f.playback.locoLockTarget, "A held left touch locked before its release.");
        r.frame(FingerRig::released(5100, 1, 4990, point));
        require(f.playback.locoLockTarget == std::optional<std::string>("Loco_00") && f.camera.manager.lastTapTime == 5100,
                "A held still left touch was no tap at its release (tappedTarget).");
    }();
    // A left touch that began and ended between two frames: processTouch at its down time with its displacement, then
    // its release; past 9 on an axis the manager calls it a drag (the camera turned), otherwise a tap.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        FingerRig r{f};
        const auto point = f.body("Loco_00");
        r.touches = 1;
        r.frame(FingerRig::released(1000, 1, 990, point, {12, 0}));
        require(f.camera.manager.released && f.camera.manager.follow.yawRate != 0 && !f.playback.locoLockTarget,
                "A quick left drag did not reach the camera as a drag.");
        r.touches = 2;
        r.frame(FingerRig::released(3000, 2, 2990, point, {3, -2}));
        require(f.playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A quick left tap did not lock the Loco under it.");
    }();
    // A left touch held across a caption frame: the clear drops it, so the first open frame after is its
    // processTouchRelease (here a tap at the stored point), and its later moves and release reach nothing.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        FingerRig r{f};
        const auto point = f.body("Loco_00");
        r.touches = 1;
        r.frame(FingerRig::hold(1000, 1, point));
        r.frame(FingerRig::hold(1050, 1, point, {40, 0}), true);
        require(f.camera.manager.touch == 1000 && f.camera.manager.dragX == 0 && r.finger.held == 1,
                "A held left touch reached the camera under a caption, or was released there.");
        r.frame(FingerRig::hold(1100, 1, point, {40, 0}));
        require(f.camera.manager.touch == 0 && f.camera.manager.dragX == 0 && !r.finger.held &&
                    f.playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "The first open frame after the clear did not release the held touch (and only release it).");
        r.frame(FingerRig::released(1200, 1, 1000, point));
        require(f.camera.manager.touch == 0 && f.playback.locoLockTarget == std::optional<std::string>("Loco_00") &&
                    f.camera.manager.lastTapTime == 1100,
                "The cleared touch's release reached the camera.");
    }();
    // A held left touch released during a caption frame is released at the next open frame.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        FingerRig r{f};
        const auto point = f.body("Loco_00");
        r.touches = 1;
        r.frame(FingerRig::hold(1000, 1, point));
        r.frame(FingerRig::released(1050, 1, 1000, point), true);
        require(f.camera.manager.touch == 1000 && !f.playback.locoLockTarget,
                "A held touch's release reached the camera under a caption.");
        r.frame(FingerRig::at(1100));
        require(f.camera.manager.touch == 0 && f.playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A held touch released under a caption was not released at the next open frame.");
    }();
    // A double tap on foot is _SetTarget(0, true): it drops the payphone attacker's lock too.
    [] {
        TapLockFixture f({});
        FingerRig r{f};
        f.payphoneLocked = true;
        r.touches = 1;
        r.frame(FingerRig::tap(30000, 1));
        r.touches = 2;
        r.frame(FingerRig::tap(30200, 2));
        require(f.camera.manager.lastTapTime == 30200 && !f.payphoneLocked,
                "A double tap on foot did not drop the payphone lock.");
    }();
    std::cout << "The camera finger: one sequence for every camera touch, closed frames drop earlier touches (the right "
                 "button's taps and drags too), the left touch is processTouch while down (its drag turns the camera) "
                 "and processTouchRelease after.\n";
}

void verifyPlayerPunchSwing()
{
    // No target: one draw, its swing sound, clip 144 from the idle, nothing hit (the draw precedes 0x2f71b4).
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        RetailRandom48 reference;
        const auto draw = reference.lrand48();
        require(drawsTo(f.random.state()) == 1 && f.fighter.meleeSounds == std::vector<int32_t>{swingSound(draw)},
                "The player's punch with no target did not draw lrand48 once and play its swing sound.");
        require(f.clip() == 144 && f.fighter.playerCombat.punchIndex == 1 && f.fighter.playerCombat.punchLast == 1 &&
                    f.fighter.playerPunching() && (f.fighter.playerCombat.movementFlags & 0x1c000000u) == 0x1c000000u,
                "From the idle Character::punch did not select 144 with +224 = +228 = 1 and +240 |= 0x1c000000.");
        require(f.fighter.payphoneOpponentHealth == 100 && f.fighter.payphoneMelee.clock.animation == 36,
                "The punch with no target hit the attacker.");
    }
    // A target in reach: the swing draw and sound first, then Character::punched's draws and sounds (a voice draw,
    // perhaps the voice, and the hit sound) with the clip 144 (flinch 83) and the Fists damage.
    {
        auto fOwner = std::make_unique<PunchFixture>(true);
        auto& f = *fOwner;
        f.press();
        RetailRandom48 reference;
        const auto swing = reference.lrand48();
        int draws = 2;
        std::vector<int32_t> sounds{swingSound(swing)};
        if (reference.lrand48() % 100 < 30) {
            static constexpr int32_t voices[] = {245, 231, 240}; // driver behaviour 0
            sounds.push_back(voices[reference.lrand48() % 3]);
            ++draws;
        }
        static constexpr int32_t hits[] = {152, 128, 139};
        sounds.push_back(hits[reference.lrand48() % 3]);
        ++draws;
        require(drawsTo(f.random.state()) == draws && f.fighter.meleeSounds == sounds,
                "The player's punch on a target did not draw the swing before Character::punched's draws, or its "
                "sounds are not the swing then the victim's.");
        require(f.fighter.payphoneOpponentHealth == 88 && f.fighter.payphoneMelee.clock.animation == 83 &&
                    f.fighter.playerCombat.punchIndex == 2,
                "The punch did not land Character::punched(144) (flinch 83, damage 12) and nextPunch.");
    }
    // A target the filter or the range refuses: still exactly the swing (draw and sound), no damage.
    for (const auto& [flags4, at] : {std::pair{0x240u, std::array<float, 3>{0, 80, 0}},
                                     std::pair{0x244u, std::array<float, 3>{0, 400, 0}}}) {
        auto fOwner = std::make_unique<PunchFixture>(true, flags4, at);
        auto& f = *fOwner;
        f.press();
        require(drawsTo(f.random.state()) == 1 && f.fighter.meleeSounds.size() == 1 &&
                    f.fighter.payphoneOpponentHealth == 100,
                "A punch the target filter or isTargetInRange refuses did not swing exactly once, or hit.");
    }
    // Each draw residue picks its sound (0: 145, 1: 146, 2: 154).
    {
        std::set<int32_t> seen;
        for (uint32_t seed = 1; seed <= 24; ++seed) {
            auto fOwner = std::make_unique<PunchFixture>(false);
            auto& f = *fOwner;
            f.random.srand48(seed);
            RetailRandom48 reference;
            reference.srand48(seed);
            const auto draw = reference.lrand48();
            f.press();
            require(f.fighter.meleeSounds == std::vector<int32_t>{swingSound(draw)},
                    "The swing sound is not lrand48() % 3's (145 / 146 / 154).");
            seen.insert(f.fighter.meleeSounds.front());
        }
        require(seen == std::set<int32_t>{145, 146, 154}, "The seeds did not reach all three swing sounds.");
    }
    // The clip follows the player's animation, not the draw: after a clip the player is in 89; a press within 500 ms
    // of the release is attack(false): from 89 the miss chain resets to s_fistsCombatSequence[1] 94, the hit chain
    // takes [+224] (92 after one hit). A press later than that goes to the idle first: 144 again.
    {
        auto missOwner = std::make_unique<PunchFixture>(false);
        auto& miss = *missOwner;
        miss.press();
        miss.advance(620);
        require(miss.clip() == 89 && !(miss.fighter.playerCombat.movementFlags & 0x10000000u) &&
                    (miss.fighter.playerCombat.movementFlags & 0x20000000u),
                "The punch clip's end did not select 89 (switchCombatAnimation: +240 &= ~0x10000000, |= 0x20000000).");
        miss.release();
        miss.press();
        require(miss.clip() == 94 && drawsTo(miss.random.state()) == 2,
                "From 89 after a miss the punch did not reset to 94, or did not draw once.");
        auto hitOwner = std::make_unique<PunchFixture>(true);
        auto& hit = *hitOwner;
        hit.press();
        hit.advance(620);
        hit.release();
        const auto before = hit.fighter.meleeSounds.size();
        hit.press();
        require(hit.clip() == 92 && hit.fighter.payphoneMelee.clock.animation == 85 &&
                    hit.fighter.meleeSounds.size() > before,
                "From 89 after a hit the punch did not take s_fistsCombatSequence[2] 92 (flinch 85).");
        auto lateOwner = std::make_unique<PunchFixture>(false);
        auto& late = *lateOwner;
        late.press();
        late.advance(620);
        late.release();
        late.advance(530); // unknown45 is the last CControlManager::update's: now <= release + 500 there
        late.press();
        require(late.clip() == 144 && late.fighter.playerCombat.punchIndex == 1,
                "A press more than 500 ms after the release did not go to the idle first (144).");
        // Review: no release yet is no window (the CControlManager ctor zeroes unknown28[2], far behind the device's
        // real time): from 89 (the lock's goToCombatIdle) the first press goes to the idle first, 144, not [1] 94.
        auto freshOwner = std::make_unique<PunchFixture>(false);
        auto& fresh = *freshOwner;
        fresh.fighter.playerGoToCombatIdle(fresh.opening, fresh.terrain);
        fresh.advance(100);
        fresh.press();
        require(fresh.clip() == 144, "The first press with no release yet ran in the 500 ms window (attack(false)).");
    }
    // A punch in progress: a press within the window returns at Character::punch's animation test (no draw, the clip
    // goes on) and is buffered (unknown28[3]); the buffered press fires once at the clip's end. A press past the
    // window (attack(true)) goes to the idle, which a punch clip does not refuse: a new 144 and draw.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.release();
        f.advance(100);
        const auto cursor = f.fighter.playerCombat.clock.cursor;
        f.press();
        require(drawsTo(f.random.state()) == 1 && f.clip() == 144 && f.fighter.playerCombat.clock.cursor == cursor &&
                    f.fighter.attackControl.buffered,
                "A press during the punch clip drew, restarted it or was not buffered.");
        f.advance(520);
        require(f.clip() == 89 || f.clip() == 144, "The buffered press did not leave the player fighting.");
        require(drawsTo(f.random.state()) == 2, "The buffered press did not punch exactly once at the clip's end.");
        // CControlManager::update returns while +240 has 0x10000000, so the Released raise waits for this clip's end.
        require(f.fighter.attackControl.buffered && f.fighter.attackControl.autoPressed,
                "The buffered press was released during its own punch.");
        f.advance(620);
        require(!f.fighter.attackControl.buffered && !f.fighter.attackControl.autoPressed &&
                    drawsTo(f.random.state()) == 2,
                "The buffered press was not released (EvVirtualButton Released) or punched twice.");
        auto againOwner = std::make_unique<PunchFixture>(false);
        auto& again = *againOwner;
        again.advance(700);
        again.press();
        again.advance(100);
        again.press();
        require(drawsTo(again.random.state()) == 2 && again.clip() == 144 &&
                    again.fighter.playerCombat.clock.cursor == 0,
                "A press past the window during a punch did not go to the idle and punch again.");
    }
    // A knocked-down player (86) neither draws nor punches: Character::punch runs only from 89 or the idle, and
    // goToIdle's 165 does not interrupt 86 (OG-457: 86 is no CControlManager lock; the press reaches the handler).
    {
        auto fOwner = std::make_unique<PunchFixture>(true);
        auto& f = *fOwner;
        f.fighter.playerCombat.clock.animation = 86;
        f.fighter.playerCombat.clock.loop = false;
        f.fighter.playerCombat.clock.endMs = 800;
        f.press();
        require(drawsTo(f.random.state()) == 0 && f.fighter.meleeSounds.empty() && !f.fighter.playerPunching(),
                "The knocked-down player swung.");
    }
    std::cout << "The player's punch: Character::punch's clip from 89 / the idle, the lrand48 % 3 swing sound before "
                 "the target test, Character::punched after it, the 500 ms attack window and the buffered press.\n";
}

// OG-457: the rest of COnFootControlHandler / CControlManager on the player's attack button and the player's clock:
// a stick move closes the 500 ms window (handleStickMove 0x32e615: resetStickState, unknown28[2] = 0 at 0x32e63c)
// while the stick is enabled (unknown12); during a CControlManager lock (the car door action) onEvent 0x32ed5d passes
// no event, but a punched reaction is no lock; CControlManager::update's 5000 ms combat exit (exitCombat 0x32d1ec,
// Character::goFromCombatToIdle 0x2f27c9: 89 -> 96 -> the idle 165) with no target held; the payphone's buffered
// press runs acquireTarget again; the player's clip ends through PlayerTest::switchAnim 0x303bb9 /
// Character::switchCombatAnimation 0x2f517d (86 / 162 -> -1 -> 164 with health, 164 -> the idle, a deferred
// animation first); the clip CityRender draws; the camera tap's goToCombatIdle; the player as category 8.
// Each fixture lives on the heap (PunchFixture, TapLockFixture: a CityOpening each).
void verifyPlayerCombatInput()
{
    // A stick move with the stick enabled closes the window: the press after it goes to the idle first (144, not 94).
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        require(!f.fighter.attackControl.stickEnabled, "handleAttackPressed did not clear unknown12 (0x32e7cc).");
        f.advance(620);
        require(f.clip() == 89 && f.fighter.attackControl.stickEnabled,
                "CControlManager::update did not set unknown12 once the punch clip ended (0x32d856).");
        f.release();
        require(f.fighter.attackControl.releaseMs.has_value(), "The release did not stamp unknown28[2].");
        f.stick();
        require(!f.fighter.attackControl.releaseMs && !f.fighter.attackControl.combo,
                "A stick move did not reset unknown28[2] (resetStickState) and close the window.");
        f.press();
        require(f.clip() == 144, "A press after a stick move ran in the 500 ms window (attack(false) from 89: 94).");
    }
    // During the punch clip the stick is disabled (unknown12 clear since the press): a stick move keeps the window.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.release();
        f.stick();
        require(f.fighter.attackControl.releaseMs == std::optional<uint32_t>(0u),
                "A stick move with unknown12 clear reached handleStickMove.");
    }
    // A CControlManager lock (the car door action): the release, the press and the stick move reach no handler; its
    // end sets unknown12 (CControlManager::unlock 0x32d445).
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.advance(620);
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.beginDoorAction(0, false); // OG-465: the door's lock is the word
        require(f.fighter.controlsLocked(), "The car door action is no CControlManager lock.");
        f.release();
        require(!f.fighter.attackControl.releaseMs && f.fighter.attackControl.combatMs == std::optional<uint32_t>(0u),
                "A release during a CControlManager lock stamped unknown28[2] or combatTimestamp.");
        f.press();
        require(drawsTo(f.random.state()) == 1 && f.clip() == 89 && f.fighter.attackControl.stickEnabled,
                "A press during a CControlManager lock reached handleAttackPressed.");
        f.fighter.attackControl.stickEnabled = false;
        f.advance(10); // CControlManager::update with the stick disabled and no punch: unknown12 = 1 there anyway
        // A buffered press already raised (unknown44): the update then raises Released and does not set unknown12, so
        // only CControlManager::unlock does.
        f.fighter.attackControl.stickEnabled = false;
        f.fighter.attackControl.buffered = f.fighter.attackControl.autoPressed = true;
        f.fighter.endDoorAction();
        f.frame(false, false, false);
        require(f.fighter.attackControl.stickEnabled && !f.fighter.controlsLocked(),
                "The lock's end did not set unknown12 (CControlManager::unlock).");
        f.release();
        require(f.fighter.attackControl.releaseMs.has_value(), "A release after the lock did not stamp unknown28[2].");
    }
    // Review (OG-457): during the lock onEvent also drops the stick move (unknown28[2] stays) and the update's own
    // Released raise (the buffered press stays), while CControlManager::update's 5000 ms combat exit (0x32d778, before
    // any event) still runs.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.advance(620);
        f.release();
        const auto stamp = f.fighter.attackControl.releaseMs;
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.beginDoorAction(0, false);
        f.stick();
        require(stamp && f.fighter.attackControl.releaseMs == stamp,
                "A stick move during a CControlManager lock reached handleStickMove.");
        f.fighter.attackControl.buffered = f.fighter.attackControl.autoPressed = true;
        f.frame(false, false, false);
        require(f.fighter.attackControl.buffered && f.fighter.attackControl.autoPressed,
                "CControlManager::update's Released raise during a CControlManager lock reached handleAttackReleased.");
        f.fighter.attackControl.buffered = f.fighter.attackControl.autoPressed = false;
        f.advance(5100);
        require(f.clip() == 96 && !f.fighter.attackControl.combatMode,
                "CControlManager::update's 5000 ms combat exit did not run during a CControlManager lock.");
    }
    // A punched reaction is no lock: during 86 the release stamps, and the press runs (enterCombat) without a swing.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.playerClip(86, 800);
        f.advance(100);
        f.release();
        require(f.fighter.attackControl.releaseMs == std::optional<uint32_t>(f.fighter.meleeRealTimeMs) &&
                    f.fighter.attackControl.combatMs == std::optional<uint32_t>(f.fighter.meleeRealTimeMs),
                "A release during the punched 86 did not reach handleAttackReleased.");
        f.press();
        require(drawsTo(f.random.state()) == 0 && f.clip() == 86 && f.fighter.attackControl.combatMode,
                "A press during the punched 86 swung or did not reach handleAttackPressed (enterCombat).");
    }
    // The 5000 ms combat exit: with no target held, 5000 ms after the last press or release, exitCombat and
    // goFromCombatToIdle: 89 -> 96 (+240 &= 0xf3ffffff); 96's end selects the idle 165 (the clock's -1).
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.release();
        require(f.fighter.attackControl.combatMode && f.fighter.attackControl.combatMs == std::optional<uint32_t>(0u),
                "The press did not enter combat (CControlManager::enterCombat) or stamp combatTimestamp.");
        f.advance(4900);
        require(f.clip() == 89 && f.fighter.attackControl.combatMode, "The player left combat before 5000 ms.");
        f.advance(200);
        require(f.clip() == 96 && !f.fighter.attackControl.combatMode &&
                    !(f.fighter.playerCombat.movementFlags & 0x0c000000u),
                "5000 ms after the release the player did not leave combat (exitCombat, goFromCombatToIdle: 96).");
        f.advance(700);
        require(f.clip() == -1 && !f.fighter.playerPunching(),
                "96's end did not select the idle 165 (switchCombatAnimation; the player's clock shows it as -1).");
        require(!cityPlayerCombatClip(f.opening.actors.back(), f.fighter).first,
                "The idle player still draws 96's held last frame (review, OG-457).");
        // Each press or release restarts the 5000 ms: a release at 3000 ms keeps the player in 89 at 6000 ms.
        auto gOwner = std::make_unique<PunchFixture>(false);
        auto& g = *gOwner;
        g.press();
        g.advance(3000);
        g.release();
        g.advance(3000);
        require(g.clip() == 89 && g.fighter.attackControl.combatMode, "A release did not restamp combatTimestamp.");
    }
    // A held target (PlayerTest +0x162) keeps the player in combat.
    {
        auto fOwner = std::make_unique<PunchFixture>(true);
        auto& f = *fOwner;
        f.press();
        f.release();
        f.advance(6000);
        require(f.clip() == 89 && f.fighter.attackControl.combatMode, "The player left combat with a target held.");
    }
    // The lock button with a target held zeroes combatTimestamp (handleLockPressed 0x32e5b2): the exit comes at once.
    [] {
        TapLockFixture f({{"Loco_00", {0, -80, 0}}});
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, true, false);
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, false, false, true);
        for (int time = 0; time < 700; time += 10) {
            f.playback.punchLocoOpponent(f.opening, f.terrain, 10, false, false);
            f.playback.updateLocoFight(f.opening, f.terrain, 10);
        }
        require(f.playback.locoLockTarget && f.playback.playerCombat.clock.animation == 89,
                "The punch press did not lock the Loco and leave the player in 89.");
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, false, true);
        require(!f.playback.locoLockTarget && f.playback.playerCombat.clock.animation == 96 &&
                    !f.playback.attackControl.combatMode,
                "The lock button's release did not reset combatTimestamp (the exit at the next update).");
    }();
    // The payphone's buffered press runs acquireTarget again (the presses the caller sees take the lock there).
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        int acquires = 0;
        f.acquire = [&] {
            ++acquires;
            f.locked = true;
            return true;
        };
        f.press();
        f.release();
        f.advance(100);
        f.press();
        require(acquires == 0 && f.fighter.attackControl.buffered && f.fighter.payphoneOpponentHealth == 100,
                "The presses the caller saw ran its acquire, or the press during the clip was not buffered.");
        f.advance(520);
        require(acquires == 1 && f.fighter.payphoneOpponentHealth == 88 && f.fighter.payphoneMelee.clock.animation == 83,
                "The buffered press did not run acquireTarget and punch the target it took.");
        f.advance(700);
        require(acquires == 1, "The update's Released raise or a later update ran acquireTarget.");
    }
    // Clip ends: 86 moves +240 0x2000 to 0x4000 and ends down (-1), which with health selects 164 at once
    // (PlayerTest::Update 0x305444); 164 ends in the idle with +240 &= ~0x80000000 and CControlManager::unlock.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.playerClip(86, 800);
        f.fighter.playerCombat.movementFlags |= 0x80002000u;
        f.advance(810);
        require(f.clip() == 164 && (f.fighter.playerCombat.movementFlags & 0x6000u) == 0x4000u,
                "86's end did not move +240 0x2000 to 0x4000 and select 164 (switchCombatAnimation, -1 with health).");
        // The clock alone (no attack-button update, which would set unknown12 itself): only the unlock sets it.
        f.fighter.attackControl.stickEnabled = false;
        for (int time = 0; time < 710; time += 10) f.fighter.updateLocoFight(f.opening, f.terrain, 10);
        require(f.clip() == -1 && !(f.fighter.playerCombat.movementFlags & 0x80000000u) &&
                    f.fighter.attackControl.stickEnabled,
                "164's end did not select the idle, clear +240 bit 31 or unlock the CControlManager (unknown12).");
        f.playerClip(162, 500);
        f.advance(510);
        require(f.clip() == 164, "162's end did not end down and select 164.");
        // A deferred animation (setNextAnimation over 164) goes first, looped with root motion.
        f.playerClip(164, 700);
        f.fighter.playerCombat.clock.nextAnimation = 86;
        f.advance(710);
        require(f.clip() == 86 && f.fighter.playerCombat.clock.loop && f.fighter.playerCombat.clock.nextAnimation == -1,
                "164's end did not select the deferred 86 (PlayerTest::switchAnim 0x303bce).");
        // Review (OG-457): with no health 86 ends down and stays there (PlayerTest::Update selects 164 only with
        // health, 0x305428..0x30542e).
        f.playerClip(86, 800);
        f.fighter.playerHealth = 0;
        for (int time = 0; time < 810; time += 10) f.fighter.updateLocoFight(f.opening, f.terrain, 10);
        require(f.clip() == -1, "A dead player's 86 end selected the get-up 164.");
    }
    // The run (PlayerTest::move 0x3026b9) replaces any clip Character::setAnimation may interrupt: a flinch, 96, 89.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.opening.runSpeed = 400;
        for (const int32_t animation : {83, 96, 89}) {
            f.playerClip(animation, 400, animation == 89);
            f.fighter.walk(f.opening, f.terrain, {0, 1}, 20, {0, -1, 0});
            require(f.fighter.player->walking && f.clip() == -1, "The run did not replace an interruptible clip.");
        }
        // Review (OG-457): PlayerTest::move returns over 86 / 164 (canAnimationBeInterrupted 0x2f148d): the clip stays.
        for (const int32_t animation : {86, 164}) {
            f.playerClip(animation, 400);
            f.fighter.walk(f.opening, f.terrain, {0, 1}, 20, {0, -1, 0});
            require(f.clip() == animation, "The run replaced a clip Character::setAnimation may not interrupt.");
        }
    }
    // CityRender draws the clock's clip: a reaction, 89 and 96; none at -1.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        const auto& actor = f.opening.actors.back();
        require(!cityPlayerCombatClip(actor, f.fighter).first, "The idle player (-1) drew a combat clip.");
        f.playerClip(86, 800);
        f.advance(300);
        const auto [clip, time] = cityPlayerCombatClip(actor, f.fighter);
        require(clip == &actor.combatClips.at(86) && time == 300, "The punched 86 is not the clip the player is drawn with.");
        for (const int32_t animation : {89, 96, 162, 164}) {
            f.playerClip(animation, 400, animation == 89);
            require(cityPlayerCombatClip(actor, f.fighter).first == &actor.combatClips.at(animation),
                    "A clip on the player's clock is not the one it is drawn with.");
        }
    }
    // The camera tap's lock is _SetTarget(hit, true), which ends in Character::goToCombatIdle (0x3012c4): 89.
    [] {
        TapLockFixture f({{"Loco_00", {60, -150, 0}}});
        const auto [action, tap] = f.touch(f.body("Loco_00"), 10000);
        require(tap.action == CityCameraTapAction::locked && f.playback.playerCombat.clock.animation == 89 &&
                    (f.playback.playerCombat.movementFlags & 0x04000000u),
                "The camera tap's lock did not take the player to the combat idle 89 (+240 |= 0x04000000).");
    }();
    // The player is category 8 (LevelObject::s_type): an NPC's punch passes Character::punch's filter on the player
    // only while PlayerTest +372 is 0 (0x2f73d0); a category 5 body would need LevelObject +4 bit 2 instead.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.fighter.payphoneAttack = CityActorAttack{"Loco_00", "Player"};
        f.fighter.payphoneEnabled["Loco_00"] = f.fighter.nextListZeroAdd(); // OG-482: script 17's Enable
        f.fighter.payphonePursuer = CityPlayerPose{{0, -80, 0}, 180};
        f.fighter.payphoneMelee.clock = RetailAnimationClock{}; // the attacker's AI selects its own clips
        f.fighter.player = CityPlayerPose{{0, 0, 0}, 0};
        const auto health = f.fighter.playerHealth;
        for (int time = 0; time < 4000 && f.fighter.playerHealth == health; time += 10)
            f.fighter.updateLocoFight(f.opening, f.terrain, 10);
        require(f.fighter.playerHealth < health, "The payphone attacker's punch never landed on the player (category 8).");
    }
    std::cout << "The player's attack button and clock: the stick move closes the window, a CControlManager lock drops "
                 "the button, the 5000 ms combat exit (89 -> 96 -> idle), the payphone's buffered acquire, the reaction "
                 "clip ends, the drawn clip, the tap's combat idle and the player's category 8.\n";
}

// OG-461: the CControlManager lock word (+0x14: CControlManager::lock 0x32d1bd / unlock 0x32d445) and its callers on
// the default Play path, the stick (unknown12 gates the walk; EvStickReleased runs handleStickReleased 0x32e5ed and
// PlayerTest::resumeAttacking 0x3015b9 in combat), the lock button under a lock and the attack button with no payphone
// attacker. Fixtures on the heap; the Loco cases in their own lambda frame.
void verifyPlayerControlLocks()
{
    // The lock word drops the stick, the press and the release; unlock clears it and sets unknown12 on foot.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        f.advance(620);
        f.release();
        const auto stamp = f.fighter.attackControl.releaseMs;
        f.fighter.controlLock();
        require(f.fighter.controlLockWord && f.fighter.controlsLocked(), "CControlManager::lock did not set +0x14.");
        f.stick();
        f.press();
        f.release();
        require(stamp && f.fighter.attackControl.releaseMs == stamp && drawsTo(f.random.state()) == 1 &&
                    f.clip() == 89,
                "The stick, press or release reached a handler under the lock word.");
        require(!f.fighter.playerStickAccepted(), "The walk took the stick under the lock word.");
        f.fighter.attackControl.stickEnabled = false;
        f.fighter.controlUnlock();
        require(!f.fighter.controlLockWord && !f.fighter.controlsLocked() && f.fighter.attackControl.stickEnabled,
                "CControlManager::unlock did not clear +0x14 or set unknown12.");
        require(f.fighter.playerStickAccepted(), "The walk refused the stick after the unlock.");
        // Seated (the driving handler active), unlock leaves unknown12 alone (0x32d44c: [r0] != [r0 + 4]).
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.vehicle->occupied = true;
        f.fighter.attackControl.stickEnabled = false;
        f.fighter.controlLock();
        f.fighter.controlUnlock();
        require(!f.fighter.controlLockWord && !f.fighter.attackControl.stickEnabled,
                "CControlManager::unlock set the on-foot unknown12 with the driving handler active.");
    }
    // The walk follows unknown12, not the punch clip: clear from the press until the update sees no clip and no
    // buffered press; PlayerTest::move still returns over 86 / 164.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        require(f.fighter.playerStickAccepted(), "The walk refused the stick before any press.");
        f.playerClip(89, 400, true);
        f.fighter.attackControl.stickEnabled = false;
        require(!f.fighter.playerStickAccepted() && !f.fighter.playerPunching(),
                "The walk took the stick with unknown12 clear (handleStickMove is not reached).");
        f.fighter.attackControl.stickEnabled = true;
        f.playerClip(93, 400);
        require(f.fighter.playerStickAccepted() && f.fighter.playerPunching(),
                "The walk followed the punch clip instead of unknown12.");
        f.playerClip(164, 400);
        require(!f.fighter.playerStickAccepted(), "The walk took the stick over 164 (PlayerTest::move returns).");
    }
    // The player's 164 end (Character::switchCombatAnimation 0x2f555a) unlocks: the lock word too.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.playerClip(164, 700);
        f.fighter.controlLock();
        f.fighter.attackControl.stickEnabled = false;
        for (int time = 0; time < 710; time += 10) f.fighter.updateLocoFight(f.opening, f.terrain, 10);
        require(f.clip() == -1 && !f.fighter.controlLockWord && f.fighter.attackControl.stickEnabled,
                "164's CControlManager::unlock did not clear the lock word.");
    }
    // The car door's end unlocks the whole word (finishedStopDriving 0x301e9a), also a script lock taken during it.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.beginDoorAction(0, true);
        f.frame(false, false, false);
        f.fighter.controlLock();
        require(f.fighter.controlsLocked(), "The lock word did not hold beside the car door action.");
        f.fighter.endDoorAction();
        require(!f.fighter.controlLockWord && !f.fighter.controlsLocked() && !f.fighter.vehicle->doorAction,
                "The car door's end did not unlock.");
    }
    // The script locks: a cinematic locks at its start and unlocks at its end (ScriptManager::setState 0x33f288 /
    // 0x33f42a); a FadeOut / FadeIn locks while it runs and unlocks at its end, unless a cinematic runs then.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        auto& p = f.fighter;
        p.syncScriptControlLock(false, false);
        require(!p.controlsLocked(), "No cinematic and no fade locked the controls.");
        p.syncScriptControlLock(true, false);
        require(p.controlsLocked(), "The cinematic's start did not lock (ScriptManager::setState 0x33f288).");
        p.attackControl.stickEnabled = false;
        p.syncScriptControlLock(true, false);
        require(p.controlsLocked(), "The lock did not hold through the cinematic.");
        p.syncScriptControlLock(false, true);
        require(p.controlsLocked() && p.attackControl.stickEnabled,
                "The cinematic's end did not unlock before its FadeIn locked again (0x33f42a, 0x33c9f2).");
        p.syncScriptControlLock(false, true);
        p.attackControl.stickEnabled = false;
        p.syncScriptControlLock(false, false);
        require(!p.controlsLocked() && p.attackControl.stickEnabled, "The FadeIn's end did not unlock (0x33cb9c).");
        // A fade ending in a cinematic leaves the lock to the cinematic's end.
        p.syncScriptControlLock(false, true);
        p.syncScriptControlLock(true, true);
        p.syncScriptControlLock(true, false);
        require(p.controlsLocked(), "A fade ending in a cinematic unlocked (isInCinematic, 0x33c936).");
        p.syncScriptControlLock(false, false);
        require(!p.controlsLocked(), "The cinematic's end did not unlock after the fade.");
        // OG-461 review: the fade locks at each step (0x33ae90 / 0x33aeea), so an unlock during it (the 164 end) is
        // locked again by the next step.
        p.syncScriptControlLock(false, true);
        p.controlUnlock();
        p.syncScriptControlLock(false, true);
        require(p.controlsLocked(), "A script fade step did not lock again after an unlock (0x33ae90 each step).");
        p.syncScriptControlLock(false, false);
        // The lock word drops the attack button.
        p.syncScriptControlLock(false, true);
        f.press();
        require(drawsTo(f.random.state()) == 0 && !p.attackControl.combatMode,
                "A press during a script fade reached handleAttackPressed.");
    }
    // EvStickReleased: handleStickReleased(false) stops the player and, in combat, PlayerTest::resumeAttacking
    // (+0x148 = 1, +240 &= ~0x200); with unknown12 clear or under a lock it reaches no handler. The press's
    // handleStickReleased(true) runs resumeAttacking too.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        auto& p = f.fighter;
        const auto stickRelease = [&] { p.punchPayphoneOpponent(f.opening, f.terrain, 0, false, f.locked, false, false, {}, true); };
        p.player->walking = true;
        p.playerCombat.movementFlags |= 0x200u;
        stickRelease();
        require(!p.player->walking && (p.playerCombat.movementFlags & 0x200u) && p.playerResumeAttack == 0,
                "The stick's release out of combat did not stop the player or ran resumeAttacking.");
        p.attackControl.combatMode = true;
        p.attackControl.combatMs = p.meleeRealTimeMs; // no 5000 ms combat exit in this frame
        p.attackControl.stickEnabled = false;
        f.playerClip(93, 400); // the update leaves unknown12 clear under a punch clip
        p.playerCombat.movementFlags |= 0x10000000u;
        stickRelease();
        require((p.playerCombat.movementFlags & 0x200u) && p.playerResumeAttack == 0,
                "The stick's release with unknown12 clear reached handleStickReleased.");
        p.attackControl.stickEnabled = true;
        p.controlLock();
        stickRelease();
        require((p.playerCombat.movementFlags & 0x200u) && p.playerResumeAttack == 0,
                "The stick's release under a lock reached handleStickReleased.");
        p.controlUnlock();
        stickRelease();
        require(!(p.playerCombat.movementFlags & 0x200u) && p.playerResumeAttack == 1,
                "The stick's release in combat did not run PlayerTest::resumeAttacking.");
        auto gOwner = std::make_unique<PunchFixture>(false);
        auto& g = *gOwner;
        g.press();
        g.advance(620);
        g.fighter.playerCombat.movementFlags |= 0x200u;
        g.press();
        require(!(g.fighter.playerCombat.movementFlags & 0x200u) && g.fighter.playerResumeAttack == 1,
                "The press in combat did not run resumeAttacking (handleStickReleased(true)).");
        auto hOwner = std::make_unique<PunchFixture>(false);
        auto& h = *hOwner;
        h.fighter.playerCombat.movementFlags |= 0x200u;
        h.press();
        require((h.fighter.playerCombat.movementFlags & 0x200u) && h.fighter.playerResumeAttack == 0,
                "The first press (out of combat) ran resumeAttacking.");
    }
    // The stick events: a held movement is a move, its return to none a release, nothing in a cinematic.
    {
        bool held = false;
        auto e = cityStickEvents(true, true, held);
        require(e.moved && !e.released && held, "A held stick was no EvStickMove.");
        e = cityStickEvents(true, false, held);
        require(!e.moved && e.released && !held, "The stick's return to none was no EvStickReleased.");
        e = cityStickEvents(true, false, held);
        require(!e.moved && !e.released, "An idle stick raised an event.");
        held = true;
        e = cityStickEvents(false, true, held);
        require(!e.moved && !e.released && !held, "The stick reached the handler in a cinematic or seated.");
    }
    // The attack button with no payphone attacker reaches handleAttackPressed: the punch swings at nothing.
    {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.fighter.payphonePursuer.reset();
        f.fighter.payphoneAttack.reset();
        f.press();
        require(drawsTo(f.random.state()) == 1 && f.clip() == 144 && f.fighter.attackControl.combatMode &&
                    !f.fighter.attackControl.stickEnabled && f.fighter.payphoneOpponentHealth == 100,
                "A press with no payphone attacker did not swing (PlayerTest::attack, Character::punch at nothing).");
        f.release();
        require(f.fighter.attackControl.releaseMs.has_value(), "The release with no payphone attacker did not stamp.");
    }
    // OG-461 review: the payphone path's press with no payphone attacker takes a fight Character as the lock (the
    // shared cityAcquireLocoTarget: _SetTarget(target, true)'s goToCombatIdle, +240 |= 0x04000000), and that lock
    // (PlayerTest +0x162) holds off CControlManager::update's 5000 ms combat exit.
    [] {
        TapLockFixture f({{"Loco_00", {0, -80, 0}}});
        f.playback.punchPayphoneOpponent(f.opening, f.terrain, 0, true, false);
        require(f.playback.locoLockTarget == std::optional<std::string>("Loco_00") &&
                    (f.playback.playerCombat.movementFlags & 0x04000000u),
                "The payphone path's press did not lock the fight Character (acquireTarget, goToCombatIdle).");
        f.playback.punchPayphoneOpponent(f.opening, f.terrain, 0, false, false, true);
        f.playback.meleeRealTimeMs += 6000;
        f.playback.punchPayphoneOpponent(f.opening, f.terrain, 0, false, false);
        require(f.playback.attackControl.combatMode,
                "The payphone path's combat exit ran with a fight Character locked (!targetLocked, 0x32d778).");
    }();
    // The lock button under a lock: onEvent drops it (the target stays, combatTimestamp is not zeroed).
    [] {
        TapLockFixture f({{"Loco_00", {0, -80, 0}}});
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, true, false);
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, false, false, true);
        require(f.playback.locoLockTarget.has_value(), "The punch press did not lock the Loco.");
        const auto stamp = f.playback.attackControl.combatMs;
        f.playback.controlLock();
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, false, true);
        require(f.playback.locoLockTarget && f.playback.attackControl.combatMs == stamp,
                "The lock button reached handleLockPressed / toggleLock under a CControlManager lock.");
        f.playback.controlUnlock();
        f.playback.punchLocoOpponent(f.opening, f.terrain, 0, false, true);
        require(!f.playback.locoLockTarget, "The lock button after the unlock did not let the target go.");
    }();
    std::cout << "The CControlManager lock word: lock / unlock, the 164 end and the door's end unlock it, the script "
                 "cinematic and fade locks, the walk on unknown12, the stick's release and resumeAttacking, the press "
                 "with no payphone attacker and the lock button under a lock.\n";
}

// OG-465: the rest of the player's CControlManager input. The car door action's lock is the lock word (lock at the
// door's start: Character::openVehicleDoor 0x2f508c / 0x2f50be, PlayerTest::updateCarInteraction 0x3041a2,
// PlayerTest::stopDriving 0x3047c6; unlock at its end: updateCarInteraction 0x304288, finishedStopDriving 0x301e9a),
// so any unlock during it ends it. The car and shop buttons are dropped under the lock only
// (COnFootControlHandler::onEvent 0x32ed5d), not during a punch: handleEnterCarPressed 0x32e5d9 -> PlayerTest::initDriving
// 0x301911 tests only isInCinematic, handleEnterShopPressed 0x32e5bd -> Shop::trigger(true). drive() runs during a punch
// and its entry replaces the punch clip (PlayerTest::moveTo's run, 0x3024a2). Fixtures on the heap, each case in its own
// lambda frame.
void verifyPlayerControlLockRemainder()
{
    // The door's lock is the word: an unlock during the door action (the 164 end, a fade's end) ends it, and a door
    // action no beginDoorAction locked (teleportTo's abandoned +372) is no lock by itself.
    [] {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.beginDoorAction(1, true);
        require(f.fighter.vehicle->doorAction && f.fighter.vehicle->doorAction->side == 1 &&
                    f.fighter.vehicle->doorAction->exiting && f.fighter.controlLockWord && f.fighter.controlsLocked(),
                "beginDoorAction did not start the door action under CControlManager::lock.");
        f.fighter.controlUnlock(); // CControlManager::unlock 0x32d445 from another caller
        require(f.fighter.vehicle->doorAction && !f.fighter.controlsLocked() && f.fighter.attackControl.stickEnabled,
                "An unlock during the car door action did not end its lock (the door lock is a state).");
        const auto stamp = f.fighter.attackControl.releaseMs;
        f.release();
        require(f.fighter.attackControl.releaseMs != stamp,
                "The attack button stayed dropped after an unlock during the car door action.");
        f.fighter.vehicle->doorAction.reset();
        f.fighter.vehicle->doorAction = CityVehiclePose::DoorAction{0, false, 0};
        require(!f.fighter.controlsLocked(), "A door action by itself locked the controls.");
    }();
    // The car button: accepted during a punch (unknown12 clear), dropped under the lock word and the door's lock.
    [] {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        f.press();
        require(f.fighter.playerPunching() && !f.fighter.attackControl.stickEnabled && f.fighter.carButtonAccepted(),
                "The car button was dropped during a punch (initDriving tests only isInCinematic).");
        f.fighter.controlLock();
        require(!f.fighter.carButtonAccepted(), "The car button reached handleEnterCarPressed under the lock word.");
        f.fighter.controlUnlock();
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.beginDoorAction(0, false);
        require(!f.fighter.carButtonAccepted(), "The car button reached its handler during the car door action.");
        f.fighter.endDoorAction();
        require(f.fighter.carButtonAccepted(), "The car button stayed dropped after the door's end.");
    }();
    // The shop button: inside the entrance, on foot and alive, also during a punch; not under the lock or seated.
    [] {
        auto fOwner = std::make_unique<PunchFixture>(false);
        auto& f = *fOwner;
        CityCheckpoint entrance{};
        entrance.name = "WeaponShop";
        entrance.position = {0, 0, 0};
        entrance.radius = 100;
        f.press();
        require(f.fighter.playerPunching() && f.fighter.canEnterShop(entrance),
                "The shop button was dropped during a punch (handleEnterShopPressed has no unknown12 test).");
        f.fighter.controlLock();
        require(!f.fighter.canEnterShop(entrance), "The shop button reached handleEnterShopPressed under the lock word.");
        f.fighter.controlUnlock();
        f.fighter.vehicle = CityVehiclePose{{500, 500, 0}, 0};
        f.fighter.beginDoorAction(0, true);
        require(!f.fighter.canEnterShop(entrance), "The shop button reached its handler during the car door action.");
        f.fighter.endDoorAction();
        require(f.fighter.canEnterShop(entrance), "The shop button stayed dropped after the door's end.");
        f.fighter.vehicle->occupied = true;
        require(!f.fighter.canEnterShop(entrance), "The shop button reached the on-foot handler while seated.");
    }();
    // drive(): the car press during a punch enters (drive() runs whatever the punch) and the entry replaces the punch
    // clip; under the lock the press is dropped and the car stays empty.
    [] {
        for (const bool locked : {false, true}) {
            auto fOwner = std::make_unique<PunchFixture>(false);
            auto& f = *fOwner;
            f.opening.vehicleActor = 0;
            auto& checkpoint = f.opening.checkpoint.emplace();
            checkpoint.position = {0, 0, 0};
            f.fighter.nextMissionVehicleActive = true;
            f.fighter.vehicle = CityVehiclePose{{200, 0, 0}, 0};
            f.press();
            require(f.fighter.playerPunching(), "The fixture's press did not punch.");
            if (locked) f.fighter.controlLock();
            f.fighter.drive(f.opening, f.terrain, {0, 0}, 16, true);
            if (locked)
                require(!f.fighter.vehicle->occupied && f.fighter.playerPunching(),
                        "drive() took the car button under a CControlManager lock.");
            else
                require(f.fighter.vehicle->occupied && f.fighter.enteredVehicle && f.clip() == -1 &&
                            !f.fighter.playerPunching() && !f.fighter.attackControl.combatMode,
                        "drive() refused the car press during a punch, kept the punch clip on the entry or kept "
                        "combatMode (PlayerTest::onTargetReached 0x3017b8 clears it).");
        }
    }();
    std::cout << "The CControlManager remainder: the door's lock is the word, the car and shop buttons follow the lock "
                 "and not the punch, and the entry replaces the punch clip.\n";
}

} // namespace city_collision
