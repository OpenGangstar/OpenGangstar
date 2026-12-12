// city_collision_test (OG-448 split): the player's lock, camera tap lock and punch.
#include "city_collision_fixture.h"

namespace city_collision {
namespace {
// OG-449 / OG-451 fixtures: the OG-447 fight (Loco_00 / Loco_01 faction 2, +4 0x244; Juan_00 faction 1, +4 0x240)
// seen by a camera behind the player, who stands at the origin facing -Y.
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
        c.aspect = 1.5f;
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
    // The 480 x 320 point a world point projects to through the frustum (CMatrix4 row-vector transform, the
    // inverse of getRayFromScreenCoordinates' dx / dy).
    std::array<int16_t, 2> screen(std::array<float, 3> p) const
    {
        const auto& m = playback.viewFrustum->viewProjection;
        const float x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        const float y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        const float w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
        return {static_cast<int16_t>(std::lround(240 + 240 * x / w)), static_cast<int16_t>(std::lround(160 - 160 * y / w))};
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
    void press() { fighter.punchPayphoneOpponent(opening, terrain, 0, true, locked); }
    void release() { fighter.punchPayphoneOpponent(opening, terrain, 0, false, locked, true); }
    void advance(int ms)
    {
        for (int time = 0; time < ms; time += 10) {
            fighter.punchPayphoneOpponent(opening, terrain, 10, false, locked);
            fighter.updateLocoFight(opening, terrain, 10);
        }
    }
    int32_t clip() const { return fighter.playerCombat.clock.animation; }
};

} // namespace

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
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(!playback.locoLockTarget, "A dead target kept the lock (PlayerTest::Update).");
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 200}; // 76 degrees above the horizontal
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(!playback.locoLockTarget, "A near-vertical target kept the lock (|n . Z| > cos 15 degrees).");
        playback.locoLockTarget = "Loco_00";
        playback.locoOpponents.at("Loco_00").pose.position = {0, -50, 150}; // 72 degrees: kept
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(playback.locoLockTarget == std::optional<std::string>("Loco_00"),
                "A target under the vertical limit lost the lock.");
        playback.locoOpponents.at("Loco_00").disabled = true; // LevelObject::disable: its scene node is hidden
        playback.punchLocoOpponent(opening, terrain, 16, false, false);
        require(!playback.locoLockTarget, "A hidden (disabled) target kept the lock (PlayerTest::Update).");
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
        const auto centre = retailVisibilityRayFromScreen(frustum, 240, 160, 480, 320);
        require(centre[0] == std::array<float, 3>{0, 500, 300}, "getRayFromScreenCoordinates did not start at the camera.");
        const auto along = retailSceneNormalizeVector(
            {centre[1][0] - centre[0][0], centre[1][1] - centre[0][1], centre[1][2] - centre[0][2]});
        const auto axis = retailSceneNormalizeVector({0, -600, -210});
        require(along[0] * axis[0] + along[1] * axis[1] + along[2] * axis[2] > 0.9999f,
                "getRayFromScreenCoordinates' screen centre is not the camera axis.");
        for (const auto& [x, y] : {std::pair{0, 0}, std::pair{480, 0}, std::pair{100, 300}}) {
            const auto ray = retailVisibilityRayFromScreen(frustum, x, y, 480, 320);
            const auto back = f.screen(ray[1]);
            require(std::abs(back[0] - x) <= 1 && std::abs(back[1] - y) <= 1,
                    "getRayFromScreenCoordinates' far point does not project back to its screen point "
                    "(farLeftUp + leftToRight * dx + upToDown * dy).");
        }
        const auto left = retailVisibilityRayFromScreen(frustum, 0, 160, 480, 320);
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
        const auto ray = retailVisibilityRayFromScreen(*f.playback.viewFrustum, point[0], point[1], 480, 320);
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
    std::cout << "The player's punch with no lock swings and hits nothing.\n";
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
    // A knocked-down player (86: a ControlManager lock) neither draws nor punches.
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

} // namespace city_collision
