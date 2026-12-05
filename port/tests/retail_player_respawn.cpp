// OG-275 (K04 / K05 Player leftovers):
//   * PlayerTest::Respawn 0x3049e5 (RetailPlayerObject::respawn) replayed against ORIGINAL ARM execution:
//     port/build/reviews/OG-275/og275_oracle.py runs the retail function under unicorn with every
//     direct callee a recorded endpoint (tests/retail_player_respawn_original.inc). The native Player
//     (the shared OG-262 fixture) must make the same direct calls in the same order with the same
//     arguments (its observer names the natively ported callees, the fixture host the forwarded ones;
//     the nested calls of the ported callees are not part of the projection) and leave the same
//     PlayerTest words Respawn stores. The nearest metatype-125 object of list 2 is the oracle's.
//   * RetailWorldPlayerRespawn (the production RetailPlayerRespawn): GetPlayer NULL, the pass-through
//     owners, and the K33 LevelObject reads of teleportTo's destination.
//   * RetailWorldPlayerCombat (the production RetailPlayerCombatSource): the Player's Character combat
//     view rows over the canonical RetailPlayerObject and the explicit stops (PlayerTest::shoot
//     0x303b6d, the Character vehicle transitions, the NPC words).
#include "retail_player_fixture.h"

#include "retail_game_object_list.h"
#include "world_host_player.h"
#include "world_host_script_objects.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace {
using namespace retail_player_fixture;

struct OriginalObject {
    std::int32_t metatype;
    std::array<float, 3> position;
};
struct OriginalRespawnCase {
    bool vehicle;
    std::uint32_t flags240;
    std::int32_t context;
    std::array<float, 3> player;
    std::vector<OriginalObject> objects;
    Lines trace;
    // PlayerTest +0xe0 health, +0xf0 flags240, +0x1a8 byte, +0x144 door, +0x13c lastUsedVehicle,
    // +0x174 car state, +0xf8 nextAnimation after Respawn.
    std::array<std::int32_t, 7> words;
};
#include "retail_player_respawn_original.inc"

struct PlayerHost final : PlayerFixtureHost {
    using PlayerFixtureHost::PlayerFixtureHost;
    bool hudIsNearShop() override { notReached("isNearShop"); }
    void hudNearShop() override { notReached("nearShop"); }
    void hudNotNearShop() override { notReached("notNearShop"); }
    void raiseNpcVehicleEvent(std::int32_t, RetailPlayerObjectWord) override { notReached("EvNPCVehicle"); }
    bool vehicleIsDead(RetailPlayerObjectWord) override { notReached("vehicle isDead"); }
    bool moveTo(RetailPlayerObjectWord) override { notReached("moveTo"); }
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override { notReached("vehicleFields"); }
    void lockControls() override { notReached("lock"); }
    void justStoleCar(RetailPlayerObjectWord) override { notReached("justStoleCar"); }
    void immobilize(RetailPlayerObjectWord) override { notReached("immobilize"); }
    float vehicleSpeed(RetailPlayerObjectWord) override { notReached("speed"); }
};
using World = FixtureWorld<PlayerHost>;

// A LevelObject of GameObjectManager list 2: its metatype and GetPosition.
struct Marker final : RetailLevelObject {
    std::int32_t type;
    RetailActorHeadingPoint at;
    Marker(RetailLevelObjectWorld &w, std::int32_t t, const std::array<float, 3> &p)
        : RetailLevelObject(w), type(t), at{p[0], p[1], p[2]} {}
    std::int32_t metatype() override { return type; }
    RetailActorHeadingPoint getPosition() override { return at; }
};

// The K14 PlayerTest::switchWeapon callees (no target).
struct Weapons final : RetailPlayerWeaponHost {
    Lines &lines;
    explicit Weapons(Lines &l) : lines(l) {}
    void hudSwitchWeapon() override { lines.push_back("CHudManager::switchWeapon()"); }
    void hudSwitchWeapon(std::int32_t id) override { lines.push_back("CHudManager::switchWeapon(" + std::to_string(id) + ")"); }
    void characterSwitchWeapon() override { lines.push_back("Character::switchWeapon"); }
    RetailLevelObject *target() override { return nullptr; }
    std::int32_t category(RetailLevelObject *) override { notReached("category"); }
    void notifyTargeted(RetailLevelObject *) override { notReached("notifyTargeted"); }
};

struct RespawnHost final : RetailPlayerRespawnHost {
    World &w;
    Weapons weapons;
    std::vector<std::shared_ptr<Marker>> &markers;
    RespawnHost(World &world, std::vector<std::shared_ptr<Marker>> &m) : w(world), weapons(world.lines), markers(m) {}
    RetailGameObjectManagerLists *gameObjectLists() override { return &w.gom; }
    RetailPlayerTeleportTarget teleportTarget(RetailLevelObject &destination) override {
        for (std::size_t i = 0; i < markers.size(); ++i)
            if (markers[i].get() == &destination) {
                w.lines.push_back("PlayerTest::teleportTo(obj" + std::to_string(i) + ")");
                // The selection (which object) is the oracle-checked part. The NaN marker of case 3
                // is selected as the first match; its destination is moved to the origin here only so
                // the native Box2D body is not handed a NaN AABB (b2BroadPhase::MoveProxy asserts in
                // Debug), which is the physics owner's input, not Respawn's.
                auto p = markers[i]->at;
                if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
                    p = {0.f, 0.f, 0.f};
                return {{0.f, 0.f, 0.f, 1.f}, {p[0], p[1], p[2]}, std::uint16_t(i), 0};
            }
        throw std::logic_error("teleportTo of an object that is no list-2 marker");
    }
    RetailPlayerWeaponHost &playerWeapons() override { return weapons; }
};

// The oracle's projection: the direct callees of Respawn.
bool direct(const std::string &line) {
    static const char *const prefixes[] = {"EventManager::raise(", "PlayerTest::", "WantedLevelManager::_processWantedLevel",
                                           "CControlManager::exitCar(", "SoundManager::playEx(", "Weapon::show",
                                           "CControlManager::unlock()", "Factions::init", "Character::setAnimation("};
    for (const auto *prefix : prefixes)
        if (line.rfind(prefix, 0) == 0)
            return true;
    return false;
}

std::string joined(const Lines &lines) {
    std::string s;
    for (const auto &l : lines)
        s += "  " + l + "\n";
    return s;
}

// The Player as the oracle configured it.
std::shared_ptr<TestPlayer> configured(World &w, Observer &observer, const OriginalRespawnCase &oc) {
    auto player = createPlayer(w);
    player->switchContext(0, false);
    if (oc.context == 1)
        player->switchContext(1, false);
    require(w.playerContext == oc.context, "the configured context word");
    auto &root = player->sceneNode()->root();
    root.setPosition(oc.player);
    root.setRotation({0.f, 0.f, 0.f, 1.f});
    root.updateAbsolutePosition(false);
    player->movementState().movementFlags = oc.flags240;
    player->setHealth(12);
    player->unknown424 = true;
    player->carState().door = RetailPlayerDoor::right; // +0x144 = 2
    player->lastUsedVehicle = testWord("used"); // +0x13c != 0
    player->carState().carState = 3;                    // +0x174
    if (oc.vehicle)
        player->carState().vehicle = testWord("car"); // Character +188
    player->nextAnimationWord() = 77;                   // +0xf8
    player->photoTargets.push_back(nullptr);
    w.factions.setFactionAsEnemy(4);
    player->setObserver(std::ref(observer));
    w.lines.clear();
    return player;
}

void replay(const OriginalRespawnCase &oc, std::size_t index) {
    World w;
    w.weapons.init();
    Observer observer(w.lines);
    auto player = configured(w, observer, oc);
    std::vector<std::shared_ptr<Marker>> markers;
    for (const auto &o : oc.objects) {
        markers.push_back(std::make_shared<Marker>(w.level, o.metatype, o.position));
        w.gom.add(*markers.back(), 2);
    }
    RespawnHost host(w, markers);
    const auto label = "case " + std::to_string(index) + ": ";
    std::string thrown;
    try {
        player->respawn(host);
    } catch (const std::exception &e) {
        thrown = e.what();
    }
    for (auto &m : markers)
        w.gom.remove(*m);
    require(thrown.empty(), label + "Respawn threw: " + thrown);
    Lines trace;
    for (const auto &line : w.lines)
        if (direct(line))
            trace.push_back(line);
    require(trace == oc.trace, label + "direct callees differ:\nnative\n" + joined(trace) + "original\n" + joined(oc.trace));
    // The words Respawn stores (setAnimation is the native Character one here, recorded in the oracle).
    const auto &wd = oc.words;
    require(player->healthField() == wd[0], label + "health = getMaxHealth()");
    require(player->unknown424 == (wd[2] != 0), label + "+0x1a8 byte");
    require(static_cast<std::int32_t>(player->carState().door) == wd[3], label + "+324 door");
    require(static_cast<bool>(player->lastUsedVehicle) == (wd[4] != 0), label + "+316 lastUsedVehicle");
    // The oracle's teleportTo is a recording endpoint, so its +372 word is the pre-teleport one. The
    // native teleportTo is the real PlayerTest::teleportTo 0x304895 (OG-179 oracle, teleportCases),
    // which stores +372 = 0 itself.
    const bool teleported = std::any_of(trace.begin(), trace.end(), [](const std::string &line) {
        return line.rfind("PlayerTest::teleportTo(", 0) == 0;
    });
    require(player->carState().carState == (teleported ? 0 : wd[5]), label + "+372 car state");
    require(player->nextAnimationWord() == wd[6], label + "+0xf8 nextAnimation");
    // flags240 = 0, then the native Character::setAnimation(-1 / 165) of this Player (the oracle's
    // endpoint): its own flag words only.
    require(wd[1] == 0, label + "the original stores flags240 = 0");
    // Respawn stores flags240 = 0 before the native setAnimation(-1 / 165), which leave it 0 here.
    require(player->movementState().movementFlags == static_cast<std::uint32_t>(wd[1]), label + "flags240 (+0xf0)");
    require(!player->carState().vehicle && player->photoTargets.empty(), label + "Character +188 / photo targets cleared");
    require((w.factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0}), label + "Factions::init");
}

// ---------------------------------------------------------------- RetailWorldPlayerRespawn
struct GameOwners final : RetailScriptGameOwners {
    World &w;
    RetailPlayerObject *current = nullptr;
    explicit GameOwners(World &world) : w(world) {}
    RetailGameObjectManagerLists *gameObjectLists() override { return &w.gom; }
    RetailLevelObjectTables &levelTables() override { return w.tables; }
    RetailPlayerObject *player() override { return current; }
    RetailWeaponManager *weaponManager() override { return &w.weapons; }
    bool gameLoaded() override { notReached("gameLoaded"); }
    bool &tutoCallContact() override { notReached("tutoCallContact"); }
    bool &tutoWantedLevel() override { notReached("tutoWantedLevel"); }
    RetailWorldAchievements &achievements() override { notReached("achievements"); }
};
struct ObjectsOwners final : RetailScriptObjectsOwners {
    World &w;
    explicit ObjectsOwners(World &world) : w(world) {}
    RetailGameObjectManagerLists *gameObjectLists() override { return &w.gom; }
    RetailActorAnimationGlobals &animation() override { notReached("animation"); }
    std::array<float, 3> cameraPosition() override { notReached("camera"); }
    RetailMiniMap *minimap() override { notReached("minimap"); }
    RetailLock &lock() override { notReached("lock"); }
    std::int32_t lrand48() override { notReached("lrand48"); }
    RetailLevelObjectKindsGlobals &kindGlobals() override { notReached("kinds"); }
};

template <class F> std::string thrownBy(F &&f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}

void respawnAdapter() {
    const auto &oc = originalRespawnCases().at(0); // on foot, no list-2 object
    World w;
    w.weapons.init();
    GameOwners game(w);
    ObjectsOwners objectOwners(w);
    RetailWorldScriptObjects objects(objectOwners);
    Weapons weapons(w.lines);
    RetailWorldPlayerRespawn respawn({game, objects, weapons});
    RetailPlayerRespawn &facade = respawn;
    const auto none = thrownBy([&] { facade.respawn(); });
    require(none.find("0x300dc9") != std::string::npos, "GetPlayer NULL: the original NULL dereference, thrown");

    Observer observer(w.lines);
    auto player = configured(w, observer, oc);
    game.current = player.get();
    facade.respawn();
    Lines trace;
    for (const auto &line : w.lines)
        if (direct(line))
            trace.push_back(line);
    require(trace == oc.trace, "RetailWorldPlayerRespawn: the original direct callees:\n" + joined(trace));

    // A metatype-125 object: teleportTo's destination reads are the K33 part's. Its GetRotation
    // (LevelObject 0x316899) reads the scene node, which this object has none of.
    auto marker = std::make_shared<Marker>(w.level, 125, std::array<float, 3>{1.f, 2.f, 3.f});
    w.gom.add(*marker, 2);
    const auto stop = thrownBy([&] { facade.respawn(); });
    w.gom.remove(*marker);
    require(stop.find("0x316899") != std::string::npos,
            "the destination reads route to the K33 LevelObject reads (GetRotation 0x316899): " + stop);
}

// ---------------------------------------------------------------- RetailWorldPlayerCombat
struct CombatHost final : RetailCharacterCombatHost {
    [[noreturn]] static void no(const char *what) { notReached(what); }
    std::int32_t combatRand48() override { no("rand"); }
    void combatPlaySound(std::int32_t) override { no("sound"); }
    std::uint32_t combatRealTime() override { no("time"); }
    std::int32_t objectCategory(RetailCombatObject) override { no("category"); }
    RetailCombatPoint objectPosition(RetailCombatObject) override { no("position"); }
    std::int32_t objectAnimation(RetailCombatObject) override { no("animation"); }
    bool objectIsDead(RetailCombatObject) override { no("dead"); }
    std::uint32_t objectFlags4(RetailCombatObject) override { no("flags4"); }
    std::int32_t objectFaction(RetailCombatObject) override { no("faction"); }
    void objectPunched(RetailCombatObject, std::int32_t, std::int32_t, RetailCombatObject) override { no("punched"); }
    void objectApplyDamage(RetailCombatObject, std::int32_t, RetailCombatObject, bool) override { no("damage"); }
    void objectShooted(RetailCombatObject, std::int32_t, RetailCombatObject) override { no("shooted"); }
    bool castRay(RetailCombatObject, const RetailCombatPoint &, const RetailCombatPoint &, RetailCombatPoint &,
                 RetailCombatPoint &, RetailCombatObject &) override {
        no("castRay");
    }
    RetailCombatObject playerObject() override { no("player"); }
    RetailCombatObject playerVehicle() override { no("vehicle"); }
    std::int32_t playerUnknown372() override { no("372"); }
    std::uint32_t playerFlags240() override { no("240"); }
    void playerClearHitByCar() override { no("hitByCar"); }
    const RetailFactions &factions() override { no("factions"); }
    RetailCombatPoint cameraPosition() override { no("camera"); }
    RetailCombatPoint cameraLookAt() override { no("camera"); }
    void hitWarning(std::int32_t) override { no("hitWarning"); }
    void controlUnlock() override { no("unlock"); }
    void addNpcAi(RetailCombatObject, std::int32_t) override { no("addAI"); }
    void addVehicleAi(RetailCombatObject, std::int32_t) override { no("addAI"); }
    void raiseNpcEvent(std::int32_t, RetailCombatObject) override { no("EvNPC"); }
    void raiseNpcDespawn(RetailCombatObject) override { no("EvNPCDespawn"); }
    void *grabBloodSplash(std::int32_t) override { no("grab"); }
    void setMaterialFlag(void *, std::uint32_t, bool) override { no("flag"); }
    void addToRoot(void *) override { no("root"); }
    void setNodeVisible(void *, bool) override { no("visible"); }
    void setNodePosition(void *, const RetailCombatPoint &) override { no("position"); }
    void updateNodeAbsolutePosition(void *, bool) override { no("absolute"); }
    bool restartBloodSplashTimeline(void *) override { no("timeline"); }
};

struct Seat final : RetailCharacterVehicle, RetailCombatSeatVehicle {
    [[noreturn]] static void no(const char *what) { notReached(what); }
    void setDriver(RetailCharacter *) override { no("setDriver"); }
    bool isLowVehicle() override { no("low"); }
    std::int32_t seatedAnimation() override { return 52; }
    RetailActorHeadingPoint getPosition() override { no("pos"); }
    RetailActorHeadingPoint getRight() override { no("right"); }
    RetailActorHeadingPoint getFront() override { no("front"); }
    RetailSceneMatrix absoluteTransformation() override { no("abs"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { no("door"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { no("door"); }
    bool immobilized() override { no("immobilized"); }
    void mobilize() override { no("mobilize"); }
    RetailCombatObject driver() override { no("driver"); }
    bool named() override { no("named"); }
    void setFlags4Bit80() override { no("bit80"); }
    void setAiTarget(RetailCombatObject) override { no("aiTarget"); }
    RetailCombatObject aiTarget() override { no("aiTarget"); }
    std::uint32_t &flags344() override { no("344"); }
    void copy188To776() override { no("776"); }
    RetailCombatObject object() override { no("object"); }
};

struct Frame final : RetailPlayerFramePart {
    [[noreturn]] static void no(const char *what) { notReached(what); }
    std::shared_ptr<Seat> seat = std::make_shared<Seat>();
    RetailPlayerObjectWord asked;
    void processWantedLevel() override { no("wanted"); }
    void controlsUpdate() override { no("controls"); }
    RetailActorHeadingPoint cameraPosition() override { no("camera"); }
    bool updateAnimation(float) override { no("animation"); }
    RetailActorHeadingPoint rootBonePosition() override { no("root"); }
    void raiseNpcVehicleEvent(std::int32_t, RetailPlayerObjectWord) override { no("event"); }
    bool vehicleIsDead(RetailPlayerObjectWord) override { no("dead"); }
    bool moveTo(RetailPlayerObjectWord) override { no("moveTo"); }
    void onObjectKilled(RetailLevelObject *) override { no("killed"); }
    bool orientTowards(const RetailActorHeadingPoint &) override { no("orient"); }
    void vehicleStop(RetailPlayerObjectWord) override { no("stop"); }
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord name) override {
        asked = name;
        return seat;
    }
    RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *) override { no("name"); }
    void ready(float) override { no("ready"); }
    void exitSniping(bool) override { no("sniping"); }
    void vehicleApplyDamage(RetailPlayerObjectWord, std::int32_t, RetailLevelObject *, bool) override { no("damage"); }
    void retypeUsedVehicle(RetailPlayerObjectWord) override { no("retype"); }
    void releaseRentedVehicle(RetailPlayerObjectWord) override { no("rent"); }
    void sampleAndSave() override { no("save"); }
    bool switchCombatAnimation() override { no("switch"); }
};

// OG-326: the K07 part of the combat view: only Character::positionInVehicle 0x2f4a79 reaches it (recorded).
struct Script final : RetailPlayerScriptPart {
    [[noreturn]] static void no(const char *what) { notReached(what); }
    std::vector<int> seated;
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord) override { no("vehicleFields"); }
    bool isInCinematic() override { no("isInCinematic"); }
    bool areBlockingCommandsSkipped() override { no("areBlockingCommandsSkipped"); }
    void playerDrives(RetailPlayerObjectWord) override { no("playerDrives"); }
    void lockControls() override { no("lockControls"); }
    void unlockControls() override { no("unlockControls"); }
    void enterCar(bool) override { no("enterCar"); }
    void exitCar(bool) override { no("exitCar"); }
    void cameraFollowPlayer() override { no("cameraFollowPlayer"); }
    void cameraGoBehind(RetailPlayerObjectWord) override { no("cameraGoBehind"); }
    void cameraGoToSide(bool) override { no("cameraGoToSide"); }
    void setTouchScreenInputs(bool) override { no("setTouchScreenInputs"); }
    void raisePlayerEvent(std::int32_t) override { no("raisePlayerEvent"); }
    void setAnimation(RetailPlayerObjectWord, std::int32_t, float, bool, bool, bool) override { no("setAnimation"); }
    void positionInVehicle(bool left) override { seated.push_back(left ? 1 : 0); }
    void justStoleCar(RetailPlayerObjectWord) override { no("justStoleCar"); }
    std::uint32_t lrand48() override { no("lrand48"); }
    void initPhysicAttributes(std::uint16_t, std::uint16_t, const std::array<float, 3> &) override {
        no("initPhysicAttributes");
    }
};

void combatView() {
    World w;
    w.weapons.init();
    auto player = createPlayer(w);
    player->switchContext(0, false);
    CombatHost host;
    RetailCharacterCombatGlobals globals;
    Frame frame;
    Script script;
    RetailWorldPlayerCombat combat({host, w.globals, globals, frame, w.charHost, script});
    RetailPlayerCombatSource &source = combat;
    auto c = source.playerCombat(*player);
    require(&c.host == &host && &c.character == &w.globals && &c.globals == &globals, "the context's world and statics");
    auto &self = c.self;
    require(self.combatSelf() == player.get() && &self.combatFlags240() == &player->movementState().movementFlags &&
                &self.combatNextAnimation() == &player->nextAnimationWord() &&
                &self.combatPunchIndex() == &player->punchIndexWord() && &self.combatAccuracy() == &player->accuracyWord(),
            "the Character words are the Player's own");
    require(self.combatCategory() == 8 && self.combatIsPlayer() && !self.combatIsDead() && !self.combatTarget(),
            "category 8 (s_type[254]), Character::isPlayer, isDead, no target");
    require(self.combatAnimation() == player->currentAnimationId() &&
                self.combatSpecificAnimation(165) == player->getSpecificAnimation(165),
            "animation reads");
    const auto at = player->getPosition();
    require(self.combatPosition() == at && self.combatFront() == player->getFront() &&
                self.combatRotation() == player->sceneNode()->root().rotation(),
            "vt+0x30 / 0x3c and the scene rotation");
    require(self.combatSetAnimation(164, 1.f, false, false, false) && player->currentAnimationId() == 164,
            "vt+0xa0 Character::setAnimation on the Player");
    require(&source.playerCombat(*player).self == &self, "one combat view per Player");
    // The current weapon's combat view: the fixture weapon has no Weapon object.
    require(thrownBy([&] { self.combatWeaponOrNull(); }).find("canonical Weapon") != std::string::npos,
            "getWeapon without a Weapon object refuses");
    // Explicit stops.
    // OG-276: PlayerTest::shoot 0x303b6d is Character::shoot 0x2f55d1 over this view (then EvPlayer(22, 2) when it
    // shot): its first statement is the device timer read (the K18 host's combatRealTime), which this host
    // refuses, so nothing is raised.
    const auto shot = thrownBy([&] { self.combatShoot(1.f, true); });
    require(shot.find("not reached: time") != std::string::npos,
            "PlayerTest::shoot runs Character::shoot over the Player view: " + shot);
    require(thrownBy([&] { self.combatHijacked(); }).find("0x2f64b9") != std::string::npos, "Character::hijacked");
    require(thrownBy([&] { self.combatThrowOutDriver(true); }).find("0x2f4cf9") != std::string::npos,
            "Character::throwOutDriver");
    // OG-326: the other four Character transitions refuse too (the original reaches them only from NPC code).
    for (const auto &[address, call] : std::vector<std::pair<std::string, std::function<void()>>>{
             {"0x2f6001", [&] { self.combatExitVehicle(true); }},
             {"0x2f390d", [&] { self.combatGetInVehicle(false); }},
             {"0x2f1921", [&] { self.combatCloseVehicleDoorFromInside(true); }}}) {
        const auto message = thrownBy(call);
        require(message.find(address) != std::string::npos &&
                    message.find("NPC::switchAnim 0x2fd99a") != std::string::npos &&
                    message.find("vtable 0x4aaf64 holds no override") != std::string::npos,
                "Character transition " + address + ": " + message);
    }
    // OG-326: Character::positionInVehicle 0x2f4a79 on the Player is the K07 part's (both sides, in order).
    self.combatPositionInVehicle(true);
    self.combatPositionInVehicle(false);
    require(script.seated == std::vector<int>{1, 0}, "combatPositionInVehicle is the K07 positionInVehicle");
    require(!thrownBy([&] { self.combatFaction(); }).empty() && !thrownBy([&] { self.combatFlags356(); }).empty() &&
                !thrownBy([&] { self.combatCategory428(); }).empty() && !thrownBy([&] { self.combatSetNpcHitByCar(true); }).empty(),
            "NPC words on the Player refuse");
    // Character +188: NULL is the original NULL dereference; a name resolves to the K20 seat.
    require(thrownBy([&] { self.combatVehicle(); }).find("+188") != std::string::npos, "no vehicle");
    player->carState().vehicle = testWord("car");
    auto &seat = self.combatVehicle();
    require(&seat == static_cast<RetailCombatSeatVehicle *>(frame.seat.get()) && frame.asked == testWord("car") &&
                seat.seatedAnimation() == 52,
            "Character +188 is the K20 seat view of the Player's vehicle");
    // Not the Player.
    auto marker = std::make_shared<Marker>(w.level, 1, std::array<float, 3>{});
    require(!thrownBy([&] { source.playerCombat(*marker); }).empty(), "playerCombat of another entity refuses");
}
} // namespace

int main() {
    int failures = 0;
    std::size_t index = 0;
    for (const auto &oc : originalRespawnCases()) {
        try {
            replay(oc, index);
        } catch (const std::exception &e) {
            ++failures;
            std::cerr << e.what() << '\n';
        }
        ++index;
    }
    const auto run = [&](const char *name, void (*check)()) {
        try {
            check();
        } catch (const std::exception &e) {
            ++failures;
            std::cerr << name << ": " << e.what() << '\n';
        }
    };
    run("RetailWorldPlayerRespawn", respawnAdapter);
    run("RetailWorldPlayerCombat", combatView);
    if (failures) {
        std::cerr << failures << " Respawn / Player combat checks failed\n";
        return 1;
    }
    std::cout << "retail_player_respawn: " << index
              << " original PlayerTest::Respawn cases matched; RetailWorldPlayerRespawn and RetailWorldPlayerCombat "
                 "checks passed\n";
    return 0;
}
