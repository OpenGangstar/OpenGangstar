// OG-158 canonical Player. Every original execution case (ORIGINAL ARM PlayerTest::Update, move,
// updateAnim, setAnim, switchAnim, Character::setAnimation / getSpecificAnimation and real
// Irrlicht scene nodes, run under unicorn by port/build/reviews/OG-158/tools/og158_cases.py over
// scripted multi-frame input) is replayed against the native RetailPlayerObject: the projected
// ordered calls through the required-interface / observer / virtual boundaries and the state line
// after every frame must hash to the original digest (FNV-1a 64 over the same text).
// The rig is the shared Player test fixture (tests/retail_player_fixture.h, OG-262).
#include "retail_player_fixture.h"
#include "session_animation_rig.h"

#include "retail_animation.h"

#include <limits>

namespace {
using namespace retail_player_fixture;

struct OriginalFrame {
    std::int32_t time, keys, ended, cinematic, pre, scene;
};
struct OriginalPlayerCase {
    std::vector<std::int32_t> params;
    std::vector<std::int32_t> rand;
    std::vector<OriginalFrame> frames;
    std::size_t lines;
    std::uint64_t digest;
};
#include "retail_player_object_original.inc"

// The endpoints the OG-158 families answer (the rest are the fixture's PlayerFixtureHost).
struct PlayerHost final : PlayerFixtureHost {
    using PlayerFixtureHost::PlayerFixtureHost;
    bool hudIsNearShop() override {
        log("CHudManager::isNearShop");
        return false;
    }
    void hudNearShop() override { notReached("nearShop"); }
    void hudNotNearShop() override { log("CHudManager::notNearShop"); }
    void raiseNpcVehicleEvent(std::int32_t, RetailPlayerObjectWord) override { notReached("EvNPCVehicle"); }
    bool vehicleIsDead(RetailPlayerObjectWord) override { notReached("vehicle isDead"); }
    bool moveTo(RetailPlayerObjectWord) override { notReached("moveTo"); }
    // ---- RetailPlayerHost (the car interaction): not reached by the on-foot families.
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override {
        RetailPlayerVehicleFields v;
        v.immobilized = immobilized;
        return v;
    }
    void lockControls() override { notReached("lock"); }
    void justStoleCar(RetailPlayerObjectWord) override { notReached("justStoleCar"); }
    void immobilize(RetailPlayerObjectWord) override { notReached("immobilize"); }
    float vehicleSpeed(RetailPlayerObjectWord) override { notReached("speed"); }
    // OG-643: PlayerTest::Stop's and switchAnim's callees (not reached by the OG-158 families).
    void vehicleStop(RetailPlayerObjectWord v) override { log("Vehicle::Stop(" + testLabel(v) + ")"); }
    std::function<void()> onReady; // what the Player holds when Character::ready is called
    void ready(float value) override {
        log("Character::ready(" + fb(value) + ")");
        if (onReady) onReady();
    }
};
using World = FixtureWorld<PlayerHost>;

std::string state(World &, TestPlayer &p) { return commonState(p); }

Lines replay(const OriginalPlayerCase &oc) {
    World w;
    w.weapons.init();

    auto player = createPlayer(w);
    Observer observer(w.lines);
    const auto &q = oc.params;
    configureCaseWords(w, *player, observer, q, oc.rand);
    configureCaseScene(w, *player, q);
    Lines out;
    for (std::size_t i = 0; i < oc.frames.size(); ++i) {
        const auto &f = oc.frames[i];
        w.host.frameTime = f.time;
        w.host.frameEnded = f.ended;
        w.host.frameCinematic = f.cinematic;
        for (std::size_t k = 0; k < 4; ++k)
            player->movementKeys[k] = (f.keys >> k) & 1;
        w.lines.clear();
        if (f.pre)
            player->stopMoving(f.pre == 2);
        player->update();
        if (f.scene)
            player->updateSceneNode();
        out.push_back("frame " + std::to_string(i));
        out.insert(out.end(), w.lines.begin(), w.lines.end());
        out.push_back(state(w, *player));
    }
    return out;
}
// Native-only (source order, PlayerTest.cpp:2033-2101 and 2106-2202): the constructor's host
// calls and words, switchContext's first-time and kept-scene paths and its save rule, applyDamage's
// armor.
void nativeChecks() {
    World w;
    w.weapons.init();
    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    // _SetTarget(0, false) (OG-170: native): CameraManager mode 0 and changeCamera false, so no
    // enterMode; Lock::setTarget(NULL). Factions::init is native (no host call).
    require((w.lines == Lines{"new PhysicAttributes(1,0)", "CameraManager::getInstance", "Lock::getInstance",
                              "Lock::setTarget(null)", "realTime"}),
            "ctor host calls");
    require((w.factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0}), "ctor Factions::init");
    require(!player->lockRequested && !player->targetLocked && !player->lockUpdatePending &&
                !player->target().entity(),
            "ctor _SetTarget(0, false) words");
    require(player->cachedMetatype() == 254 && w.tables.category[254] == 8 && player->flags() == 3 &&
                player->healthField() == 300 && player->maxHealthField() == 300 &&
                player->currentAnimationId() == 999999 && (player->flags240() & 0xff) == 1 &&
                player->weaponState().cash == 10000 && w.playerContext == -1 && player->unknown388 == 1000,
            "ctor words");
    auto *body = player->characterPhysics()->actor().body();
    require(body->GetMass() == 0.01f && body->GetShapeList()->GetFilterData().categoryBits == 2 &&
                body->GetShapeList()->GetFilterData().maskBits == 0xffff,
            "ctor body");
    // OG-746: the b2BodyDef of 0x3038ca..0x3038fa allows sleep, unlike PhysicAttributes::CreateBody's: at rest for Box2D's
    // half a second (b2_timeToSleep) the Player's body sleeps.
    require(!body->IsSleeping(), "OG-746: the Player's body starts awake");
    for (int i = 0; i < 20; ++i)
        w.physicsWorld.Step(0.033f, 10);
    require(body->IsSleeping(), "OG-746: the Player's body at rest does not sleep");
    body->WakeUp();
    const Lines first{"ScriptManager::freezeRunningScripts(-1)", "ScriptManager::unlockFrozenScripts",
                      "WantedLevelManager::resetWantedLevel", "constructScene(./char_pthug.bdae)",
                      "Character::bindAnimation(Bip01-node)", "GS3DStuff::SetMaterialFiltering(0,1)",
                      "GS3DStuff::SetCulling(2)",
                      "Box2DUserInfo(FindAMesh)", "CHudManager::switchWeapon(0)", "CHudManager::showCash(1)",
                      "GS3DStuff::sky(0)", "Map::setMap(0)", "CHudManager::retroEffect(0)"};
    // OG-363: Character +172 (Character::getSkinMesh 0x2f1485) is 0 after Character(int) 0x2f3231.
    require(player->skinMeshNode() == nullptr, "Character +172 skin mesh is NULL before the first switchContext");
    w.lines.clear();
    player->switchContext(0, false);
    require(w.lines == first && w.playerContext == 0 && player->currentAnimationId() == 165, "switchContext(0) first");
    // switchContext copies the context's AnimationInfo (+164..+176, 0x301b2e..0x301b3a): +172 is that context's
    // bindAnimation FindAMesh node (0x2f251a / 0x2f2520).
    const void *normalMesh = player->skinMeshNode();
    require(normalMesh && w.bindings.size() == 1 && normalMesh == w.bindings[0]->meshInstance(),
            "switchContext(0): Character +172 is context 0's bindAnimation FindAMesh node");
    auto *normal = player->sceneNode();
    // The native part of the new scene's preparation (OG-170): SetMaterialFlag 16/2/4 and the four
    // SetColor calls on the scene's one mesh material; CleanNode leaves the scene (no "_PIVOT").
    {
        const auto &material = normal->materialLibrary().at(0)->state();
        RetailMaterialState expected;
        expected.setFlag(16, true);
        expected.setFlag(2, true);
        expected.setFlag(4, true);
        expected.setColor(0xff3f3f3fu, 3);
        expected.setColor(0xffffffffu, 0);
        expected.setColor(0xffffffffu, 1);
        expected.setColor(0xffe5e5e5u, 2);
        require(material.flags == expected.flags && material.vertexColorControl == expected.vertexColorControl &&
                    material.emissive == 0xff3f3f3fu && material.diffuse == 0xffffffffu &&
                    material.ambient == 0xffffffffu && material.specular == 0xffe5e5e5u &&
                    material.dirtyFlags == expected.dirtyFlags,
                "switchContext scene materials");
        require(normal->root().parent() == &w.graph.root(), "switchContext scene root addChild after CleanNode");
    }
    w.lines.clear();
    player->switchContext(0, true);
    require(w.lines.empty(), "switchContext to the current context returns at once");
    player->switchContext(1, true);
    require(w.lines.back() == "SaveGame::SampleAndSave" && w.lines[3] == "constructScene(./char_pthug_jail.bdae)" &&
                player->sceneNode() != normal && w.playerContext == 1,
            "switchContext(1) first, with the save");
    require(w.bindings.size() == 2 && player->skinMeshNode() != normalMesh &&
                static_cast<const void *>(player->skinMeshNode()) == w.bindings[1]->meshInstance(),
            "switchContext(1): Character +172 is context 1's FindAMesh node");
    w.lines.clear();
    player->switchContext(0, true);
    require(static_cast<const void *>(player->skinMeshNode()) == normalMesh && w.bindings.size() == 2,
            "switchContext back to context 0 copies its kept AnimationInfo +172 again (no new bindAnimation)");
    require(player->sceneNode() == normal &&
                std::find(w.lines.begin(), w.lines.end(), "constructScene(./char_pthug.bdae)") == w.lines.end() &&
                w.lines.back() == "SaveGame::SampleAndSave",
            "switchContext back to a kept context scene");
    player->contextArmor[0] = 30;
    player->setHealth(300);
    player->applyDamage(50, nullptr, false);
    require(player->contextArmor[0] == -20 && player->healthField() == 280, "applyDamage armor first");
    player->applyDamage(10, nullptr, true);
    require(player->healthField() == 270, "applyDamage bypassing armor");
}

// OG-170: Factions (0x2fbf79..0x2fc02d), PlayerTest::_SetTarget 0x301261 with a replacement and
// back to NULL, and GS3DStuff::CleanNode 0x2dc2cd.
struct TargetObject final : RetailLevelObject {
    std::int32_t category;
    TargetObject(RetailLevelObjectWorld &w, std::int32_t c) : RetailLevelObject(w), category(c) {}
    std::int32_t levelCategory() override { return category; }
};
std::shared_ptr<const RetailActorSceneSource> pivotSource(bool pivotLeaf) {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "pivot.bdae";
    const auto node = [](const char *uid, const char *display, std::int32_t parent) {
        CityNode n{};
        n.name = uid;
        n.displayName = display;
        n.parent = parent;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        return n;
    };
    m.nodes.push_back(node("a", "door_PIVOT", -1)); // a pivot with a child: kept
    m.nodes.push_back(node("b", "door", 0));
    m.nodes.push_back(node("c", pivotLeaf ? "x_PIVOT_y" : "x_pivot", -1)); // strstr is case-sensitive
    m.visualScenes.push_back({"visual", "visual", 0, 3});
    return result;
}
// OG-179: PlayerTest::teleportTo 0x304895 on foot over this Player (the call sequence is the
// RetailPlayer original cases, tests/retail_player.cpp): ResetPlayerTest's facing and camera offset,
// the scene rotation, SetPosition and the forwarded callees.
void og179Checks() {
    World w;
    w.weapons.init();
    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    player->switchContext(0, false);
    auto &root = player->sceneNode()->root();
    root.setPosition({10.f, 20.f, 0.f});
    root.setRotation({0.f, 0.f, 0.70710677f, 0.70710677f});
    root.updateAbsolutePosition(false);
    const auto front = player->getFront();
    player->carState().carState = RetailPlayerCarState::entering;
    w.lines.clear();
    const RetailPlayerTeleportTarget target{{0.f, 0.f, 1.f, 0.f}, {120.f, -40.f, 5.f}, 3, 9};
    player->teleportTo(target);
    require(player->carState().carState == 0, "teleportTo stores +372 = 0");
    require((player->facing == std::array<float, 3>{front[0], front[1], front[2]}),
            "ResetPlayerTest stores facing = GetFront() (before the new rotation)");
    require((player->cameraOffset == std::array<float, 3>{0.f, 1.f, 0.f}), "ResetPlayerTest camera offset");
    require((root.rotation() == RetailSceneQuaternion{0.f, 0.f, 1.f, 0.f}), "sceneNode->setRotation(GetRotation())");
    const auto at = player->getPosition();
    require(at[0] == 120.f && at[1] == -40.f && at[2] == 5.f, "Character::SetPosition(GetPosition())");
    const auto has = [&](const std::string &line) {
        return std::find(w.lines.begin(), w.lines.end(), line) != w.lines.end();
    };
    require(has("GS3DStuff::s_vehicle=0") && has("CHudManager::walking") &&
                has("PhysicAttributes::Init(3,9," + vecs(std::array<float, 3>{at[0], at[1], at[2]}) + ")"),
            "teleportTo forwarded callees");
}

// OG-643: this Player over the bodies it shares with CityRender's player (retail_player.h): move 0x3026b9, setAnim
// 0x3018d1, Character::Stop 0x2f1d3d and switchAnim's idle cases, hand-computed from the ARM.
struct AimTarget final : RetailLevelObject {
    RetailActorHeadingPoint at{};
    int reads = 0;
    using RetailLevelObject::RetailLevelObject;
    std::int32_t levelCategory() override { return 5; }
    RetailActorHeadingPoint getPosition() override {
        ++reads;
        return at;
    }
};
void og643Checks() {
    const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    World w;
    w.weapons.init();
    auto player = createPlayer(w);
    player->switchContext(0, false);
    std::vector<std::int32_t> q(pCommonParamCount, 0);
    q[pMaterial] = 1; // not water (0)
    configureCaseScene(w, *player, q); // at (10, 20, 0), identity rotation: front (0, -1, 0)
    auto &m = player->movementState();
    auto &clock = m.animation;
    clock.speedMultiplier = 1;
    require(near(player->getFront()[1], -1.f), "the fixture's front is not -Y");

    // ---- setAnim's root cache is the clock's, the word the next root step is measured from (0x2f351c).
    clock.cachedRoot = {10.f, -64.f, 7.f};
    player->setAnim(188, true, true, false, 1.f);
    require((clock.animation == 188 && clock.cachedRoot == std::array<float, 3>{1.5f, -2.5f, 7.f}),
            "setAnim did not store the root node's X / Y into the clock's cache (0x301906 / 0x301908)");
    CityAnimationChannel root{};
    root.transform = CityAnimationTransform::translation;
    root.keys = CityAnimationKeys{{188000, {1.5f, -2.5f, 7.f, 0.f}}, {188100, {1.5f, -42.5f, 7.f, 0.f}}};
    const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto step = session_animation::advance(clock, 10.f, &root, identity, true);
    require(step.bodyVelocity && near((*step.bodyVelocity)[0], 0.f) && near((*step.bodyVelocity)[1], -4.f),
            "the first step after setAnim does not start from the new clip's own root (4 m/s ahead)");
    clock.cachedRoot = {3.f, 4.f, 5.f};
    player->setAnim(188, true, true, false, 1.f); // the same clip: setAnimation returns 0 (0x2f1e4a)
    player->setAnimation(165, 1.f, true, false, false); // vt+0xa0 alone
    require((clock.animation == 165 && clock.cachedRoot == std::array<float, 3>{3.f, 4.f, 5.f}),
            "a refused setAnim or a plain setAnimation moved the root cache");

    // ---- move with a locked target 5 m ahead.
    auto target = std::make_shared<AimTarget>(w.level);
    target->at = {10.f, -480.f, 0.f};
    player->setPlayerTarget(target, false);
    require(player->targetLocked, "_SetTarget did not lock");
    const auto offset = player->cameraOffset;
    const auto idle = [&] {
        player->setAnimation(165, 1.f, true, false, false);
        m.movementFlags = 0x10000001u;
        target->reads = 0;
        w.lines.clear();
    };
    idle();
    player->unknown357 = true;
    player->move(0.f, 1.f);
    require(clock.animation == 179 && !clock.loop && clock.rootMotion && clock.directionalMotion &&
                m.movementFlags == 0x10000204u && !player->unknown357 && player->unknown308 == 100.f,
            "the locked run forward: 179, mode 0x204, +0x165 0, +308 100");
    require(near(player->facing[0], 0.f) && near(player->facing[1], -1.f) && player->cameraOffset == offset &&
                w.lines.empty(),
            "the locked run's facing; no camera read or offset step");
    require(target->reads == 2, "the target's GetPosition is read at 0x302780 and 0x302906, got " +
                                    std::to_string(target->reads));
    idle();
    player->move(3.1415927f, 1.f);
    require(clock.animation == 173 && clock.directionalMotion && near(player->facing[1], 1.f), "the locked run back: 173");
    idle();
    player->move(3.1415927f, .5f);
    require(clock.animation == 150 && m.movementFlags == 0x10000202u && near(clock.rate, 1.f),
            "the locked walk back: 150, mode 0x202, setAnim's rate");
    target->at = {10.f, -30.f, 0.f}; // 50 cm: only sideways or back
    idle();
    player->move(0.f, 1.f);
    require(near(player->facing[0], 0.f) && near(player->facing[1], 0.f), "a locked move into a target within 100 cm");
    clock.animation = 164;
    player->unknown357 = true;
    player->move(0.f, 1.f);
    require(clock.animation == 164 && player->unknown357, "move over the get-up 164");
    clock.animation = 165;

    // ---- the water clamp of an unordered magnitude (0x302c6c: not less than the limit, so the limit).
    player->setPlayerTarget(nullptr, false);
    q[pWater] = q[pMaterial];
    configureCaseScene(w, *player, q);
    idle();
    m.movementFlags = 2u | 0x200u; // the walk's start clip still runs: no setAnim over the rate
    player->move(0.f, std::numeric_limits<float>::quiet_NaN());
    require(near(clock.rate, 1.4f) && w.lines == Lines{"CameraManager::getPosition"}, "the water clamp of a NaN magnitude");

    // ---- Character::Stop within PlayerTest::Stop, on foot and with a vehicle.
    auto &body = *player->characterPhysics()->actor().body();
    for (const bool seated : {false, true}) {
        if (seated)
            player->carState().vehicle = testWord("car");
        idle();
        m.movementFlags = 0x10000204u;
        body.SetLinearVelocity(b2Vec2(3.f, 4.f));
        body.SetAngularVelocity(1.f);
        clock.cachedRoot = {3.f, 4.f, 5.f};
        player->RetailPlayerObject::stop();
        require(clock.animation == 212 && !clock.loop && !clock.rootMotion && m.movementFlags == 0x10000201u &&
                    clock.cachedRoot[0] == 3.f,
                "Character::Stop: mode 1, 212 without root motion, the cache untouched");
        require(body.GetLinearVelocity().x == 0.f && body.GetLinearVelocity().y == 0.f && body.GetAngularVelocity() == 0.f,
                "PlayerTest::Stop's body stores");
        const bool stopped = !w.lines.empty() && w.lines.front() == "Vehicle::Stop(" + testLabel(testWord("car")) + ")";
        require(stopped == seated, "PlayerTest::Stop's vehicle->Stop");
        clock.animation = 164;
        player->RetailPlayerObject::stop();
        require(clock.animation == 164, "the get-up 164 did not refuse Character::Stop's 212");
        clock.animation = 165;
    }
    player->carState().vehicle.reset();

    // ---- stopMoving's clip and its end (0x303eee), and 96's (0x303dcc).
    w.host.frameEnded = 1;
    const auto readies = [&] {
        return std::count(w.lines.begin(), w.lines.end(), "Character::ready(" + fb(1.f) + ")");
    };
    for (const bool combat : {false, true}) {
        player->carState().combatMode = combat;
        idle();
        m.movementFlags = 0x204u;
        player->stopMoving(false);
        require(clock.animation == 198 && clock.rootMotion && m.movementFlags == 0x201u, "stopMoving's 198 and mode 1");
        player->updateAnim(16.f);
        require(clock.animation == 165 && clock.loop && m.movementFlags == 1u && readies() == int(combat),
                "198's end: the idle, ready in combat, 0x200 cleared");
        player->setAnimation(96, 1.f, false, false, false);
        w.lines.clear();
        player->updateAnim(16.f);
        require(clock.animation == (combat ? 96 : 165) && readies() == int(combat), "96's end: ready or the idle");
    }
    // 0x303f0c..0x303f26: after the idle is selected, and with targetLocked (+0x162) alone too; 0x303dcc reads only
    // combatMode (+0x164).
    player->carState().combatMode = false;
    player->targetLocked = true;
    std::int32_t atReady = 0;
    w.host.onReady = [&] { atReady = clock.animation; };
    idle();
    player->setAnimation(198, 1.f, false, true, false);
    player->updateAnim(16.f);
    require(clock.animation == 165 && readies() == 1 && atReady == 165, "198's end with a locked target: the idle, then ready");
    player->setAnimation(96, 1.f, false, false, false);
    w.lines.clear();
    player->updateAnim(16.f);
    require(clock.animation == 165 && readies() == 0, "96's end reads no targetLocked");
    w.host.onReady = nullptr;
    player->targetLocked = false;
}

void og170Checks() {
    // ---- Factions
    RetailFactions factions;
    require((factions.relations() == std::array<std::int32_t, 6>{}), "Factions::s_factions is .bss zero");
    factions.setFactionAsEnemy(4);
    factions.init();
    require((factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0}), "Factions::init");
    factions.setFactionAsEnemy(1);
    factions.setFactionAsFriendly(5);
    factions.setFactionAsNeutral(2);
    require(factions.isFactionEnemy(1) && !factions.isFactionFriendly(1) && factions.isFactionFriendly(5) &&
                factions.isFactionNeutral(2) && !factions.isFactionEnemy(2),
            "Factions setters / predicates");
    bool threw = false;
    try {
        (void)factions.isFactionNeutral(6);
    } catch (const std::out_of_range &) {
        threw = true;
    }
    require(threw, "Factions index outside 0..5");

    // ---- _SetTarget
    World w;
    w.weapons.init();
    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    auto npc = std::make_shared<TargetObject>(w.level, 5);
    auto car = std::make_shared<TargetObject>(w.level, 3);
    player->lockRequested = true;
    player->lockUpdatePending = true;
    w.lines.clear();
    player->setPlayerTarget(npc, true);
    require((w.lines == Lines{"NPC::notifyTargeted(1)", "CameraManager::getInstance",
                              "CameraManager::enterMode(1,3e99999a,0)", "Character::goToCombatIdle",
                              "Lock::getInstance", "Lock::setTarget(object)"}),
            "_SetTarget(npc, true) calls");
    require(player->target().entity() == npc && player->targetLocked && !player->lockUpdatePending &&
                player->lockRequested,
            "_SetTarget(npc, true) words");
    w.lines.clear();
    player->setPlayerTarget(car, false); // the previous NPC is released; no camera change
    require((w.lines == Lines{"NPC::notifyTargeted(0)", "Character::goToCombatIdle", "Lock::getInstance",
                              "Lock::setTarget(object)"}),
            "_SetTarget(car, false) calls");
    w.lines.clear();
    player->setPlayerTarget(nullptr, true); // flags240 & 0xfe == 0: enterMode(0)
    require((w.lines == Lines{"CameraManager::getInstance", "CameraManager::getInstance",
                              "CameraManager::enterMode(0,3e99999a,0)", "Lock::getInstance", "Lock::setTarget(null)"}),
            "_SetTarget(0, true) calls");
    require(!player->target().entity() && !player->targetLocked && !player->lockRequested, "_SetTarget(0, true) words");
    w.lines.clear();
    player->movementState().movementFlags |= 0x2u; // a movement mode other than 0/1
    player->setPlayerTarget(nullptr, true);
    require((w.lines == Lines{"CameraManager::getInstance", "Lock::getInstance", "Lock::setTarget(null)"}),
            "_SetTarget(0, true) while moving");
    w.lines.clear();
    w.host.targets.cameraMode = 1; // the lock camera returns to the follow camera
    player->setPlayerTarget(nullptr, false);
    require((w.lines == Lines{"CameraManager::getInstance", "CameraManager::getInstance",
                              "CameraManager::enterMode(0,3e99999a,0)", "Lock::getInstance", "Lock::setTarget(null)"}),
            "_SetTarget(0, false) in lock mode");

    // ---- CleanNode
    retailCleanNode(static_cast<RetailActorScene *>(nullptr)); // CleanNode(NULL) returns
    auto kept = std::make_shared<RetailActorScene>(pivotSource(false));
    auto &visual = *kept->root().children().at(0);
    const auto before = visual.children();
    retailCleanNode(kept.get());
    require(visual.children() == before && before.size() == 2 && before[0]->children().size() == 1,
            "CleanNode keeps a \"_PIVOT\" node with a child and non-pivot leaves");
    auto leaf = std::make_shared<RetailActorScene>(pivotSource(true));
    threw = false;
    try {
        retailCleanNode(leaf.get());
    } catch (const std::logic_error &) {
        threw = true;
    }
    require(threw, "CleanNode removal inside an actor scene has no native owner");
}
} // namespace

int main(int argc, char **argv) {
    std::string dump;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--dump")
            dump = argv[i + 1];
    int failures = 0;
    try {
        nativeChecks();
    } catch (const std::exception &e) {
        std::cerr << "native check: " << e.what() << '\n';
        ++failures;
    }
    try {
        og170Checks();
    } catch (const std::exception &e) {
        std::cerr << "OG-170 check: " << e.what() << '\n';
        ++failures;
    }
    try {
        og179Checks();
    } catch (const std::exception &e) {
        std::cerr << "OG-179 check: " << e.what() << '\n';
        ++failures;
    }
    try {
        og643Checks();
    } catch (const std::exception &e) {
        std::cerr << "OG-643 check: " << e.what() << '\n';
        ++failures;
    }
    std::size_t index = 0, lineTotal = 0;
    std::ofstream file;
    if (!dump.empty())
        file.open(dump);
    for (const auto &oc : originalPlayerCases()) {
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
        std::cerr << failures << " of " << index << " original Player cases differ\n";
        return 1;
    }
    std::cout << "retail_player_object: " << index << " original multi-frame cases, " << lineTotal
              << " projected lines matched\n";
    return 0;
}
