// OG-203 (K05): RetailWorldPlayerFrame, the K05 part of the Player host facade
// (world_host_player_frame.h). world_host_player_frame_original.inc is the original ARM code run under
// unicorn (port/build/reviews/OG-203/og203_oracle.py): PlayerTest::orientTowards 0x302241,
// PlayerTest::onObjectKilled 0x304c05, Vehicle::rent(false) 0x308129, PlayerTest::setLastUsedVehicle
// 0x301ebd and PlayerTest::setVehicle 0x301f01. The test runs the production part over native owners
// (the Player, the GameObjectManager lists and their named Vehicles, the EventManager, lrand48, the
// CControlManager, the CameraManager, the WantedLevelManager word, SaveGame) against those rows, and
// checks the explicit strict stops.
#include "world_host_player_frame.h"

#include "filesystem.h"
#include "retail_actor_animation.h"
#include "retail_actor_graph.h"
#include "retail_actor_heading.h" // OG-614: retailActorQuaternionMultiply
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_npc.h"
#include "retail_player.h" // OG-614: retailPlayerOrientTurn
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_save.h"
#include "retail_scene.h" // OG-614: retailSceneNormalizeVector, retailSceneYawQuaternion
#include "retail_trail.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "retail_weapon_manager.h"
#include "world_host_player_vehicle.h"
#include "world_host_spawn.h"
#include "world_host_targets.h"
#include "world_host_vehicle_attributes.h"
#include "world_session_strict_hosts.h"
#include "session_test_support.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <process.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_player_frame_original.inc"
};

std::size_t checks = 0;
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
    ++checks;
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
bool contains(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }
// The original NULL dereference (RetailPlayerNullDereference), not any other rejection.
template <class F> bool isNullDereference(F f) {
    try {
        f();
    } catch (const RetailPlayerNullDereference &) {
        return true;
    } catch (const std::exception &) {
        return false;
    }
    return false;
}
std::vector<std::string> section(const std::string &name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (name == l.section)
            out.emplace_back(l.line);
    return out;
}
std::vector<std::string> sectionsStarting(const char *prefix) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (std::strncmp(l.section, prefix, std::strlen(prefix)) == 0 && (out.empty() || out.back() != l.section))
            out.emplace_back(l.section);
    return out;
}
std::string join(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &l : lines)
        out += l + "\n";
    return out;
}
std::uint32_t bits(float f) {
    std::uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
float fromBits(std::uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}
std::string hx(std::uint32_t v) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%08x", v);
    return buffer;
}
template <std::size_t N> std::string hexes(const std::array<float, N> &v) {
    std::string out;
    for (std::size_t i = 0; i < N; ++i)
        out += (i ? "," : "") + hx(bits(v[i]));
    return out;
}
template <std::size_t N> std::array<float, N> parseFloats(const std::string &text) {
    std::array<float, N> out{};
    std::size_t at = 0;
    for (std::size_t i = 0; i < N; ++i) {
        const auto next = text.find(',', at);
        out[i] = fromBits(static_cast<std::uint32_t>(std::stoul(text.substr(at, next - at), nullptr, 16)));
        at = next + 1;
    }
    return out;
}
// "key=value" of a section name.
std::string field(const std::string &name, const std::string &key) {
    const auto at = name.find(" " + key + "=");
    if (at == std::string::npos)
        throw std::runtime_error("oracle section without " + key + ": " + name);
    const auto begin = at + key.size() + 2;
    return name.substr(begin, name.find(' ', begin) - begin);
}

// ---- LevelObject world (genuine owners, test-owned lock/highlight), as tests/world_host_vehicle_world.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K05 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K05 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
    // ScriptManager::isInCinematic, setAnimation's guard (OG-603: the move-to walk's setAnim): no cinematic.
    bool inCinematic() override { return false; }
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K05 fixtures"); }
};
struct NoWeapons final : RetailWeaponObjects {
    RetailWeaponState *createWeapon(std::int32_t) override { throw std::logic_error("no weapons"); }
    RetailLevelObject *createRocket() override { throw std::logic_error("no rockets"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("no weapons"); }
    void destroyWeapon(RetailWeaponState &) override { throw std::logic_error("no weapons"); }
};
// An s_type 5 object (NPC +428 is the only NPC word onObjectKilled reads).
struct TestNpc final : RetailCharacter {
    std::int32_t word428 = 0;
    std::int32_t reads428 = 0;
    using RetailCharacter::RetailCharacter;
    void applyDamage(std::int32_t, RetailLevelObject *, bool) override { throw std::logic_error("not reached"); }
    void walkToLocation(const RetailActorHeadingPoint &) override { throw std::logic_error("not reached"); }
    void runToLocation(const RetailActorHeadingPoint &) override { throw std::logic_error("not reached"); }
    RetailWeapon *getWeapon() override { throw std::logic_error("not reached"); }
    std::int32_t npcCategory428() override { return ++reads428, word428; }
    void setNpcHitByCar(bool) override { throw std::logic_error("not reached"); }
    void setPlayerHitByCar() override { throw std::logic_error("not reached"); }
};
// The Player with fixed GetRight / GetFront answers (the oracle's vt+0x38 / vt+0x3c endpoints).
class TestPlayer final : public RetailPlayerObject {
  public:
    using RetailPlayerObject::RetailPlayerObject;
    std::optional<RetailActorHeadingPoint> right, front;
    RetailActorHeadingPoint getRight() override { return right ? *right : RetailPlayerObject::getRight(); }
    RetailActorHeadingPoint getFront() override { return front ? *front : RetailPlayerObject::getFront(); }
};
// A Character +188 seat whose Vehicle the K20 RetailSpawnSeatVehicles answers.
struct Seat final : RetailCharacterVehicle {
    void setDriver(RetailCharacter *) override { throw std::logic_error("not reached"); }
    bool isLowVehicle() override { throw std::logic_error("not reached"); }
    std::int32_t seatedAnimation() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint getPosition() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint getRight() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint getFront() override { throw std::logic_error("not reached"); }
    RetailSceneMatrix absoluteTransformation() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { throw std::logic_error("not reached"); }
    RetailLevelObject *driver() override { throw std::logic_error("not reached"); }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle *answer = nullptr;
    RetailVehicle &vehicle(RetailCharacterVehicle &) override {
        if (!answer)
            throw std::logic_error("no seat");
        return *answer;
    }
};
// K12: the RetailWorldSound playSound contract (SoundManager +140 = 1; playEx(id, NULL, loop, 1.0f, 0,
// true, 1.0f, NULL); +140 = 0), recorded in the oracle's words.
struct Sound final : RetailPlayerSoundPart {
    std::vector<std::string> *log = nullptr;
    void playSound(std::int32_t sound, bool loop) override {
        log->push_back("playEx " + std::to_string(sound) + " pos=0 loop=" + std::to_string(loop ? 1 : 0) +
                       " vol=3f800000 0 1 3f800000 cb=0 +140=1");
    }
    void stopSound(std::int32_t) override { throw std::logic_error("not a K05 callee"); }
};
struct Receiver final : RetailEventReceiver {
    std::vector<std::string> *log = nullptr;
    RetailLevelObject *vehicle = nullptr;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        require(ai != nullptr, "EvPlayer / EvNPCVehicle are AI events");
        std::string line = "raise id=" + std::to_string(event.eventId()) + " +8=" + std::to_string(ai->value());
        if (event.eventId() == 19)
            line += std::string(" +12=") + (ai->subject() == nullptr ? "null" : ai->subject() == vehicle ? "vehicle" : "other");
        log->push_back(line);
    }
};
struct Combat final : RetailPlayerCombatSource {
    std::vector<std::string> *log = nullptr;
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &player) override {
        log->push_back(std::string("playerCombat ") + (dynamic_cast<RetailPlayerObject *>(&player) ? "player" : "other"));
        throw std::logic_error("K05 combat view (recorded)");
    }
};
// K41: SaveGame::SampleAndSave's first read; with no loaded game nothing else is read or written.
struct SaveSource final : RetailSaveSource {
    std::int32_t gameLoadedReads = 0;
    [[noreturn]] static void unread(const char *what) {
        throw std::logic_error(std::string("SaveGame::SampleAndSave read ") + what + " with no game loaded");
    }
    bool gameLoaded() override { return ++gameLoadedReads, false; }
    std::int32_t scriptCount() override { unread("scriptCount"); }
    std::optional<std::int32_t> savedScript(std::int32_t) override { unread("savedScript"); }
    std::int32_t cash() override { unread("cash"); }
    std::int32_t ammo(std::int32_t, std::int32_t) override { unread("ammo"); }
    RetailSaveWeaponState weapon(std::int32_t, std::int32_t) override { unread("weapon"); }
    std::int32_t contextArmor(std::int32_t) override { unread("contextArmor"); }
    SavePosition position() override { unread("position"); }
    bool flag(RetailSaveFlag) override { unread("flag"); }
    std::int32_t statCount() override { unread("statCount"); }
    std::int32_t stat(std::int32_t) override { unread("stat"); }
    std::int32_t achievementCount() override { unread("achievementCount"); }
    bool achievementCompleted(std::int32_t) override { unread("achievementCompleted"); }
    std::int32_t context() override { unread("context"); }
    std::int32_t weaponLimit() override { unread("weaponLimit"); }
    std::uint8_t playerFlag383() override { unread("playerFlag383"); }
};

// The protected LevelObject stores (the loaders' writes), reached through a derived member pointer.
struct Store final : RetailLevelObject {
    static void flags(RetailLevelObject &o, std::uint32_t v) { (o.*(&Store::setFlags))(v); }
    static void type(RetailLevelObject &o, std::uint8_t v) { (o.*(&Store::storeObjectType))(v); }
    static void scene(RetailLevelObject &o, std::shared_ptr<RetailActorScene> v) {
        (o.*(&Store::storeSceneNode))(std::move(v));
    }
};

std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "char_pthug.bdae";
    CityNode node{};
    node.name = "body-node";
    node.parent = -1;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    m.nodes.push_back(node);
    m.visualScenes.push_back({"visual", "visual", 0, 1});
    return result;
}

b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path scratchDirectory() {
    const auto path = session_test::freshTestDirectory("og203_player_frame");
    std::filesystem::create_directories(path / "data");
    std::filesystem::create_directories(path / "saves");
    return path;
}

struct Rig;
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::int32_t realTime() override { return 0; }
    bool isInCinematic() override { return false; }
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
    RetailPlayerTargetHost &targetWorld() override { return *this; }
    void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
        throw std::logic_error("notifyNpcTargeted (not reached)");
    }
    RetailPlayerTargetCamera &camera() override { return *this; }
    void combatIdle(RetailTargetEntity &) override { throw std::logic_error("combatIdle (not reached)"); }
    RetailPlayerTargetLock &lock() override { return *this; }
    std::int32_t mode() override { return 0; }
    void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {}
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    // PlayerTest::setVehicle's bookkeeping: the K05 part, as RetailWorldPlayerHost forwards it.
    void retypeUsedVehicle(RetailPlayerObjectWord vehicle) override;
    void releaseRentedVehicle(RetailPlayerObjectWord previous) override;

    // OG-255 enterUnnamedSpawnedCar: while `enter` is bound, the rows of PlayerTest::initDriving /
    // startDriving / stopDriving go where RetailWorldPlayerHost (K04) sends them: the K05 rows to this
    // rig's RetailWorldPlayerFrame, the K06 rows to the real RetailWorldPlayerVehicle, and the K07 / K12 /
    // camera rows (production RetailWorldPlayerScript stops strictly at several) are recorded here.
    struct Enter {
        RetailWorldPlayerVehicle *vehicle = nullptr;
        RetailPlayerObjectWord car;
        std::vector<std::string> trace;
        std::string label(RetailPlayerObjectWord word) const {
            return !word ? "null" : word == car ? "car" : "word " + std::to_string(word.id());
        }
    };
    Enter *enter = nullptr;
    Enter &bound(const char *row) {
        if (!enter)
            throw std::logic_error(std::string("not a K05 fixture row: ") + row);
        return *enter;
    }
    void record(const char *row, const std::string &value = {}) {
        bound(row).trace.push_back(value.empty() ? std::string(row) : std::string(row) + " " + value);
    }
    bool areBlockingCommandsSkipped() override { return record("areBlockingCommandsSkipped"), false; }
    void setTouchScreenInputs(bool on) override { record("setTouchScreenInputs", on ? "1" : "0"); }
    void cameraGoBehind(RetailPlayerObjectWord v) override { record("cameraGoBehind", bound("cameraGoBehind").label(v)); }
    void stopSound(std::int32_t id) override { record("stopSound", std::to_string(id)); }
    void playSound(std::int32_t id, bool loop) override {
        record("playSound", std::to_string(id) + (loop ? " loop" : ""));
    }
    void raisePlayerEvent(std::int32_t id) override { record("raisePlayerEvent", std::to_string(id)); }
    void playerDrives(RetailPlayerObjectWord v) override { record("playerDrives", bound("playerDrives").label(v)); }
    void positionInVehicle(bool left) override { record("positionInVehicle", left ? "left" : "right"); }
    void lockControls() override { record("lockControls"); }
    // K06 rows.
    void vehicleStartDriving(RetailPlayerObjectWord v) override {
        record("vehicleStartDriving", bound("vehicleStartDriving").label(v));
        enter->vehicle->vehicleStartDriving(v);
    }
    void vehicleStopDriving(RetailPlayerObjectWord v) override {
        record("vehicleStopDriving", bound("vehicleStopDriving").label(v));
        enter->vehicle->vehicleStopDriving(v);
    }
    void rotateSceneToVehicle(RetailPlayerObjectWord v) override {
        record("rotateSceneToVehicle", bound("rotateSceneToVehicle").label(v));
        enter->vehicle->rotateSceneToVehicle(v);
    }
    void copyVehiclePhysicInfo(RetailPlayerObjectWord v) override {
        record("copyVehiclePhysicInfo", bound("copyVehiclePhysicInfo").label(v));
        enter->vehicle->copyVehiclePhysicInfo(v);
    }
    float vehicleSpeed(RetailPlayerObjectWord v) override {
        record("vehicleSpeed", bound("vehicleSpeed").label(v));
        return enter->vehicle->vehicleSpeed(v);
    }
    // K05 rows.
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord v) override;
    RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *seat) override;
    // OG-603: the K05 rows of PlayerTest::Update's move-to block and of PlayerTest::moveTo, forwarded to the rig's
    // RetailWorldPlayerFrame as RetailWorldPlayerHost forwards them (world_host_player_context.cpp).
    void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord v) override;
    bool vehicleIsDead(RetailPlayerObjectWord v) override;
    bool moveTo(RetailPlayerObjectWord v) override;
    bool orientTowards(const RetailActorHeadingPoint &direction) override;
    RetailActorHeadingPoint rootBonePosition() override;
};

struct Rig {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    PlayerHost playerHost;
    TestPlayer *playerObject = nullptr;
    RetailPlayerGlobals playerGlobals;
    RetailFactions factions;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0};
    NoWeapons weaponObjects;
    StrictWeaponHost weaponHost;
    StrictWeaponManagerHost weaponManagerHost;
    RetailEventManager events;
    RetailRandom48 random;
    RetailWantedLevelManager wanted;
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    StrictVehicleHost vehicleHost;
    StrictControlHost controlHost;
    std::unique_ptr<RetailControlManager> controls;
    RetailCameraManager camera;
    std::vector<std::string> log;
    Sound sound;
    Combat combat;
    Seats seats;
    RetailVehicle *seatAsked = nullptr;
    std::filesystem::path scratch = scratchDirectory();
    ResourceFileSystem files{scratch / "data", scratch / "saves"};
    SaveSource saveSource;
    std::int32_t wantedLevelAtProcess = -1;
    std::unique_ptr<RetailWorldPlayerFrame> part;

    Rig() {
        tables.setup();
        mesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        navigation.buffers.resize(1);
        for (std::size_t i = 0; i < 8; ++i)
            navigation.buffers[0].neighbors[i] = {std::uint16_t(i < 6 ? UINT16_MAX : 0)};
        navigation.buffers[0].roadFlags = {0};
        navigation.buffers[0].overlaps.resize(1);
        navigation.cliffVertexKeys.resize(6);
        navigation.materialBuffers.fill(0);
        terrain = std::make_unique<RetailHeightTerrain>(mesh, navigation);
        controls = std::make_unique<RetailControlManager>(controlHost, events);
        sound.log = &log;
        combat.log = &log;
        part = std::make_unique<RetailWorldPlayerFrame>(RetailWorldPlayerFrameOwners{
            [this]() -> RetailPlayerObject * { return playerObject; },
            [this]() { return &gom; },
            [this]() -> RetailWantedLevelManager & { return wanted; },
            [this]() { wantedLevelAtProcess = wanted.level; },
            [this]() -> RetailControlManager & { return *controls; },
            [this]() -> RetailEventManager & { return events; },
            camera,
            [](const RetailActorAnimationBinding &) { return std::shared_ptr<RetailActorPose>(); },
            combat,
            sound,
            random,
            []() -> RetailMiniMap * { return nullptr; },
            [this](RetailVehicle &v) {
                seatAsked = &v;
                return std::shared_ptr<RetailNpcVehicle>();
            },
            seats,
            files,
            saveSource});
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed, as the objects below).
    TestPlayer &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            auto &owned = *new std::shared_ptr<TestPlayer>(std::make_shared<TestPlayer>(*world9, *world));
            playerObject = owned.get();
            characterHost.who = playerObject;
        }
        return *playerObject;
    }
    // A Vehicle that went through Vehicle::Load's Car record (+240 = record word 72), pooled so no scene is
    // constructed; no explosion animator, no engine sound type.
    struct NoScenes final : RetailLevelObjectFactory {
        std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
            throw std::logic_error("no scenes in the K05 fixtures");
        }
        std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
            throw std::logic_error("no scenes in the K05 fixtures");
        }
    } noScenes;
    struct NoCarSounds final : CarSoundCallbacks {
        bool isSoundPlaying(int, int) override { throw std::logic_error("no CarSounds"); }
        int play(int, bool, float, float) override { throw std::logic_error("no CarSounds"); }
        void stop(int, int) override { throw std::logic_error("no CarSounds"); }
        void setPitch(int, int, float) override { throw std::logic_error("no CarSounds"); }
        void setVolume(int, int, float) override { throw std::logic_error("no CarSounds"); }
    };
    struct LoadHost final : StrictVehicleHost {
        NoCarSounds callbacks;
        std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &) override { return nullptr; }
        CarSoundCallbacks &carSoundCallbacks() override { return callbacks; }
    } loadHost;
    RetailVehicle &loadedVehicle(std::int32_t word72) {
        auto &v = object(std::make_shared<RetailVehicle>(level, *world, loadHost));
        CityVehicleDefinition d{};
        d.model = "og203_car.bdae";
        d.objectFields = {0x200, 0, 0, 0}; // flags4 0x200: the pooled scene path
        d.scale = {1, 1, 1};
        d.vehicleWords.fill(0);
        d.vehicleWords[0] = word72;          // record +72: Vehicle +240
        d.vehicleWords[(176 - 72) / 4] = 99; // record +176: no Init*Sounds
        for (std::uint32_t offset : {84u, 108u, 116u, 132u, 172u})
            d.textFields[offset] = "";
        v.load(d, 3, noScenes);
        return v;
    }
    template <class T> T &object(std::shared_ptr<T> value) { return **new std::shared_ptr<T>(std::move(value)); }
    RetailLevelObject &plain() { return object(std::make_shared<RetailLevelObject>(level)); }
    RetailVehicle &vehicle(const char *name = nullptr) {
        auto &v = object(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        if (name) {
            v.setName(name);
            gom.add(v, 0);
        }
        return v;
    }
    TestNpc &npc() { return object(std::make_shared<TestNpc>(character)); }
    // OG-255: the Player's object word of an object (the Vehicle* PlayerTest +312 / +316 hold).
    RetailPlayerObjectWord word(RetailLevelObject &value) { return player().objectWords().word(value); }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}
void PlayerHost::retypeUsedVehicle(RetailPlayerObjectWord vehicle) { rig->part->retypeUsedVehicle(vehicle); }
void PlayerHost::releaseRentedVehicle(RetailPlayerObjectWord previous) { rig->part->releaseRentedVehicle(previous); }
std::shared_ptr<RetailCharacterVehicle> PlayerHost::vehicleObject(RetailPlayerObjectWord v) {
    record("vehicleObject", bound("vehicleObject").label(v));
    return rig->part->vehicleObject(v);
}
RetailPlayerObjectWord PlayerHost::vehicleWord(const RetailCharacterVehicle *seat) {
    record("vehicleWord");
    return rig->part->vehicleWord(seat);
}
void PlayerHost::raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord v) { rig->part->raiseNpcVehicleEvent(id, v); }
bool PlayerHost::vehicleIsDead(RetailPlayerObjectWord v) { return rig->part->vehicleIsDead(v); }
bool PlayerHost::moveTo(RetailPlayerObjectWord v) { return rig->part->moveTo(v); }
bool PlayerHost::orientTowards(const RetailActorHeadingPoint &direction) { return rig->part->orientTowards(direction); }
RetailActorHeadingPoint PlayerHost::rootBonePosition() { return rig->part->rootBonePosition(); }

// ------------------------------------------------------------------ PlayerTest::orientTowards 0x302241
void orientTowards() {
    std::size_t cases = 0;
    for (const auto &name : sectionsStarting("orientTowards ")) {
        const auto direction = parseFloats<3>(field(name, "d"));
        const auto right = parseFloats<3>(field(name, "r"));
        const auto front = parseFloats<3>(field(name, "f"));
        const auto rotation = parseFloats<4>(field(name, "q"));
        const auto dt = parseFloats<1>(field(name, "t"))[0];
        Rig rig;
        auto &player = rig.player();
        Store::scene(player, std::make_shared<RetailActorScene>(sourceFixture()));
        player.sceneNode()->root().setRotation(rotation);
        player.right = right;
        player.front = front;
        player.unknown336 = dt;
        player.facing = {9.f, 9.f, 9.f};
        const bool result = rig.part->orientTowards(direction);
        std::vector<std::string> got{"getRotation", "setRotation " + hexes(player.sceneNode()->root().rotation()),
                                     "= " + std::to_string(result ? 1 : 0) + " facing " + hexes(player.facing)};
        const auto want = section(name);
        require(got == want, name + ": native\n" + join(got) + "original\n" + join(want));
        // OG-614 (OG-602 review F5): the shared arithmetic retailPlayerOrientTurn (retail_player.cpp, CityRender's
        // orientPlayerTowards) on the same case: GetRight . direction.normalize(), the node rotation * quaternion(0, 0,
        // angle) and `aligned` reproduce the original's setRotation and return value bit for bit. OG-625: production
        // retailPlayerOrientTowards (the rig.part->orientTowards check above) runs this same body.
        const auto turn = retailPlayerOrientTurn({right[0], right[1], right[2]},
                                                 retailSceneNormalizeVector({direction[0], direction[1], direction[2]}), dt);
        const auto turned = retailActorQuaternionMultiply(rotation, retailSceneYawQuaternion(turn.angle));
        std::vector<std::string> shared{"getRotation", "setRotation " + hexes(turned),
                                        "= " + std::to_string(turn.aligned ? 1 : 0) + " facing " + hexes(player.facing)};
        require(shared == want, name + ": retailPlayerOrientTurn\n" + join(shared) + "original\n" + join(want));
        ++cases;
    }
    require(cases == 9, "orientTowards oracle cases");
    // NULL scene node (+16): the original dereferences it.
    Rig rig;
    auto &player = rig.player();
    player.right = RetailActorHeadingPoint{1.f, 0.f, 0.f};
    player.front = RetailActorHeadingPoint{0.f, 1.f, 0.f};
    require(contains(rejection([&] { rig.part->orientTowards({1.f, 0.f, 0.f}); }), "sceneNode (+16)"),
            "orientTowards without a scene node is the original NULL dereference");
    std::cout << "orientTowards: " << cases << " original cases\n";
}

// ------------------------------------------------------------------ PlayerTest::onObjectKilled 0x304c05
// A seed whose first lrand48 has the remainder class (mod 6) of the oracle draw.
std::uint32_t seedFor(std::int64_t draw) {
    for (std::uint32_t seed = 1;; ++seed) {
        RetailRandom48 r;
        r.srand48(seed);
        if (r.lrand48() % 6 == draw % 6)
            return seed;
    }
}
void onObjectKilled() {
    std::size_t cases = 0;
    for (const auto &name : sectionsStarting("onObjectKilled ")) {
        const int category = std::stoi(field(name, "category"));
        const int kind = std::stoi(field(name, "npc428"));
        const int v240 = std::stoi(field(name, "v240"));
        const auto flags = static_cast<std::uint32_t>(std::stoul(field(name, "flags"), nullptr, 16));
        const auto drawText = field(name, "draws");
        std::vector<std::int64_t> draws;
        if (drawText != "-")
            draws.push_back(std::stoll(drawText));
        // Vehicle +240 is Vehicle::Load's Car record word 72: the Vehicle rows run on a loaded Vehicle.
        Rig rig;
        std::vector<std::string> got;
        rig.log.clear();
        rig.sound.log = &got;
        Receiver receiver;
        receiver.log = &got;
        rig.events.attach(22, &receiver);
        RetailLevelObject *target = nullptr;
        TestNpc *npc = nullptr;
        if (category == 5) {
            npc = &rig.npc();
            npc->word428 = kind;
            target = npc;
        } else if (category == 3) {
            auto &loaded = rig.loadedVehicle(v240);
            require(loaded.kind240() == v240, name + ": Vehicle::Load +240");
            target = &loaded;
        } else {
            target = &rig.plain();
        }
        rig.tables.category[77] = category;
        Store::type(*target, 77);
        Store::flags(*target, flags);
        const std::uint32_t seed = draws.empty() ? 1u : seedFor(draws[0]);
        rig.random.srand48(seed);
        RetailRandom48 reference;
        reference.srand48(seed);
        const auto before = reference.state();
        rig.part->onObjectKilled(target);
        auto want = section(name);
        std::size_t drawn = 0;
        std::vector<std::string> expected;
        for (const auto &line : want) {
            if (line.rfind("lrand48 ", 0) == 0)
                ++drawn;
            else if (line.rfind("= ", 0) != 0)
                expected.push_back(line);
        }
        require(want.back() == "= +140 0 unused draws " + std::to_string(draws.size() - drawn), name + ": oracle tail");
        for (std::size_t i = 0; i < drawn; ++i)
            (void)reference.lrand48();
        require(rig.random.state() == (drawn ? reference.state() : before), name + ": lrand48 draws");
        require(got == expected, name + ": native\n" + join(got) + "original\n" + join(expected));
        ++cases;
    }
    require(cases == 172, "onObjectKilled oracle cases");
    // A NULL killed object (Update passes the locked target, never NULL).
    Rig rig;
    require(contains(rejection([&] { rig.part->onObjectKilled(nullptr); }), "byte +36"),
            "onObjectKilled(NULL) is the original NULL dereference");
    std::cout << "onObjectKilled: " << cases << " original cases\n";
}

// ------------------------------------------------------------------ setVehicle / setLastUsedVehicle / rent
void vehicleBookkeeping() {
    std::size_t cases = 0;
    // PlayerTest::setVehicle 0x301f01 through RetailPlayerObject::setVehicleWord and this part.
    for (const auto &name : sectionsStarting("setVehicle ")) {
        const bool same = field(name, "same") == "1";
        const int spawnType = std::stoi(field(name, "spawnType"));
        if (spawnType < 0)
            continue; // GameObjectManager counts[-1]: the native lists reject a negative category
        Rig rig;
        auto &player = rig.player();
        auto &car = rig.vehicle("car");
        car.setSpawnType(spawnType);
        rig.gom.addGameObjectOfType(spawnType);
        if (same)
            player.lastUsedVehicle = rig.word(car);
        const auto typeBefore = rig.gom.typeCount(spawnType), elevenBefore = rig.gom.typeCount(11);
        player.setVehicleWord(rig.word(car));
        const auto want = section(name);
        const bool retyped = std::find(want.begin(), want.end(), "setSpawnType 11") != want.end();
        if (retyped) {
            const auto remove = "RemoveGameObjectOfType " + std::to_string(spawnType);
            require(std::find(want.begin(), want.end(), remove) != want.end(), name + ": oracle remove");
            require(car.getSpawnType() == 11 && rig.gom.typeCount(11) == elevenBefore + (spawnType == 11 ? 0 : 1) &&
                        (spawnType == 11 || rig.gom.typeCount(spawnType) == typeBefore - 1),
                    name + ": the GameObjectManager type bookkeeping");
        } else {
            require(car.getSpawnType() == spawnType && rig.gom.typeCount(spawnType) == typeBefore &&
                        rig.gom.typeCount(11) == elevenBefore,
                    name + ": no retype of the last used Vehicle");
        }
        require(want.back() == "= +316 vehicle=1" && player.lastUsedVehicle == rig.word(car) &&
                    player.hasVehicleWord(),
                name + ": +316 / +188");
        ++cases;
    }
    // PlayerTest::setLastUsedVehicle 0x301ebd (the previous Vehicle's rent bit).
    for (const auto &name : sectionsStarting("setLastUsedVehicle ")) {
        const bool previous = field(name, "previous") == "1";
        const auto flags = static_cast<std::uint32_t>(std::stoul(field(name, "flags"), nullptr, 16));
        Rig rig;
        auto &player = rig.player();
        auto &old = rig.vehicle("old");
        auto &fresh = rig.vehicle("new");
        fresh.setSpawnType(5); // a placed Vehicle (s_type 5 -> the used-vehicle retype)
        rig.gom.addGameObjectOfType(5);
        old.aiFlags() = flags;
        Store::flags(old, 0x20); // shown on the minimap
        if (previous)
            player.lastUsedVehicle = rig.word(old);
        player.setVehicleWord(rig.word(fresh));
        const auto want = section(name);
        const bool rented = want.size() == 2 && want[0] == "rent 0 self=1";
        if (rented)
            require(old.aiFlags() == (flags & ~0x10000u) && (old.flags() & 0x20u) == 0,
                    name + ": Vehicle::rent(false) on the previous Vehicle");
        else
            require(old.aiFlags() == flags && (old.flags() & 0x20u) != 0, name + ": no rent(false)");
        require(want.back() == "= +316 new=1" && player.lastUsedVehicle == rig.word(fresh),
                name + ": +316");
        ++cases;
    }
    // Vehicle::rent(false) 0x308129 (the flags344 store; showHighlight(-1) with no highlight returns;
    // displayOnMinimap(false) clears flags4 0x20 with no MiniMap).
    for (const auto &name : sectionsStarting("rent false ")) {
        const auto flags = static_cast<std::uint32_t>(std::stoul(field(name, "flags"), nullptr, 16));
        if (!(flags & 0x10000u))
            continue; // setLastUsedVehicle calls rent(false) only with the bit set
        Rig rig;
        auto &v = rig.vehicle("old");
        v.aiFlags() = flags;
        Store::flags(v, 0x21);
        rig.part->releaseRentedVehicle(rig.word(v));
        const auto want = section(name);
        require(want.size() == 3 && want[0] == "showHighlight -1 self=1" &&
                    want[1] == "displayOnMinimap self=1 visible=0 animate=1",
                name + ": oracle callees");
        char expected[64];
        std::snprintf(expected, sizeof expected, "= flags 0x%x", v.aiFlags());
        require(want[2] == expected && (v.flags() & 0x20u) == 0 && (v.flags() & 1u) != 0,
                name + ": native " + expected + ", original " + want[2]);
        ++cases;
    }
    require(cases == 3 + 5 + 3, "vehicle bookkeeping oracle cases");
    std::cout << "setVehicle / setLastUsedVehicle / rent(false): " << cases << " original cases\n";
}

// ------------------------------------------------------------------ the other rows over their owners
void owners() {
    Rig rig;
    auto &player = rig.player();
    // processWantedLevel: WantedLevelManager +8 = 0 before _processWantedLevel.
    rig.wanted.level = 4;
    rig.part->processWantedLevel();
    require(rig.wanted.level == 0 && rig.wantedLevelAtProcess == 0, "WantedLevelManager +8 = 0; _processWantedLevel");
    // cameraPosition: CameraManager::getPosition of the current camera.
    const auto at = rig.camera.position();
    require(rig.part->cameraPosition() == RetailActorHeadingPoint{at[0], at[1], at[2]}, "CameraManager::getPosition");
    // exitSniping on an on-foot CControlManager: its handler test fails, nothing changes.
    rig.controls->locked = true;
    rig.part->exitSniping(false);
    require(rig.controls->isLocked() && rig.controls->active() == RetailControlHandlerKind::onFoot,
            "CControlManager::exitSniping(false) on foot");
    // controlsUpdate reaches CControlManager::update (its first read is the strict control host).
    const auto update = rejection([&] { rig.part->controlsUpdate(); });
    require(contains(update, "RetailControlHost::"), "CControlManager::update reaches its control host: " + update);
    // ready / switchCombatAnimation: the Player's combat view.
    rig.log.clear();
    require(contains(rejection([&] { rig.part->ready(1.f); }), "K05 combat view") &&
                contains(rejection([&] { rig.part->switchCombatAnimation(); }), "K05 combat view") &&
                rig.log == std::vector<std::string>{"playerCombat player", "playerCombat player"},
            "Character::ready / switchCombatAnimation run over the Player's combat view");
    // sampleAndSave: SaveGame::SampleAndSave reads gameLoaded and writes nothing with no game.
    rig.part->sampleAndSave();
    require(rig.saveSource.gameLoadedReads == 1 && !std::filesystem::exists(rig.scratch / "saves" / "Gangstar2.sav"),
            "SaveGame::SampleAndSave(GetDefaultFilename())");
    // updateAnimation / rootBonePosition without an AnimationInfo.
    require(rig.part->updateAnimation(16.f), "Character::updateAnimation with a NULL AnimationInfo root returns true");
    require(contains(rejection([&] { rig.part->rootBonePosition(); }), "AnimationInfo root (+168)"),
            "setAnim's root getPosition with no AnimationInfo is the original NULL dereference");

    // ---- the Vehicles the Player's object words hold
    auto &car = rig.vehicle("car");
    const auto carWord = rig.word(car);
    Store::flags(car, 4);
    require(!rig.part->vehicleIsDead(carWord), "Vehicle::isDead (health 100)");
    rig.part->vehicleApplyDamage(carWord, 150, &player, true);
    require(rig.part->vehicleIsDead(carWord), "Vehicle::applyDamage(amount) then isDead");
    // Vehicle::Stop on a disabled Vehicle returns at its enabled test (flags4 bit 0 clear).
    car.aiFlags() = 7;
    rig.part->vehicleStop(carWord);
    require(car.aiFlags() == 7, "Vehicle::Stop on a disabled Vehicle");
    // EvNPCVehicle(19) {+8 type, +12 the near Vehicle}.
    std::vector<std::string> events;
    Receiver receiver;
    receiver.log = &events;
    receiver.vehicle = &car;
    rig.events.attach(19, &receiver);
    rig.part->raiseNpcVehicleEvent(10, carWord);
    rig.part->raiseNpcVehicleEvent(10, {});
    require(events == std::vector<std::string>{"raise id=19 +8=10 +12=vehicle", "raise id=19 +8=10 +12=null"},
            "EventManager::raise(EvNPCVehicle): " + join(events));
    // vehicleObject: the K20 seat view of the Vehicle the word holds.
    require(contains(rejection([&] { rig.part->vehicleObject(carWord); }), "gave no seat") && rig.seatAsked == &car,
            "PlayerTest::getVehicle resolves the K20 seat of the word's Vehicle");
    // vehicleWord: the Player's object word of the K20 Vehicle behind a seat (Character::setVehicle by
    // identity). The same Vehicle is the same word; NULL is the empty word.
    Seat seat;
    rig.seats.answer = &car;
    require(rig.part->vehicleWord(&seat) == carWord && !rig.part->vehicleWord(nullptr),
            "Character::setVehicle by identity: the seat's Vehicle word");
    // An unnamed Vehicle (SpawnGameObject 0x315a15 deletes a spawned object's name) has a word like any other.
    auto &unnamed = rig.vehicle();
    require(unnamed.name() == nullptr, "the fixture Vehicle is unnamed");
    rig.seats.answer = &unnamed;
    const auto unnamedWord = rig.part->vehicleWord(&seat);
    require(unnamedWord && unnamedWord != carWord && rig.part->vehicleWord(&seat) == unnamedWord &&
                !rig.part->vehicleIsDead(unnamedWord),
            "an unnamed Vehicle enters the Player's object words by identity");
    // The empty word is the original NULL dereference; a word this Player never issued and a word whose
    // object died name no live LevelObject; a word of a LevelObject that is not a Vehicle.
    require(isNullDereference([&] { rig.part->vehicleIsDead({}); }), "the empty word (NULL Vehicle*)");
    require(contains(rejection([&] { rig.part->vehicleIsDead(RetailPlayerObjectWord(9999)); }),
                     "names no live LevelObject"),
            "a word this Player never issued");
    RetailPlayerObjectWord deadWord;
    {
        // A plain LevelObject: ~Vehicle reaches the K08 host (the fixtures' Vehicles are never destroyed).
        auto dead = std::make_shared<RetailLevelObject>(rig.level);
        deadWord = rig.word(*dead);
        require(rig.player().objectWords().object(deadWord, "test") == dead.get() && rig.word(*dead) == deadWord,
                "the word of a live object answers that object");
    }
    require(contains(rejection([&] { rig.part->vehicleIsDead(deadWord); }), "names no live LevelObject"),
            "a word whose object died");
    require(rig.word(car) == carWord,
            "a live object keeps its word after another object's word died");
    auto &marker = rig.plain();
    // holds: GS3DStuff::checkForDespawn's pointer compare of +368 / +312 / +316 (no dereference).
    const auto &words = rig.player().objectWords();
    require(words.holds(carWord, &car) && !words.holds(carWord, &marker) && !words.holds(carWord, nullptr),
            "holds compares a word with an object by identity");
    require(!words.holds({}, &car) && !words.holds(RetailPlayerObjectWord(9999), &car) && !words.holds(deadWord, &car),
            "the empty, an unissued and a dead word hold no object (no throw)");
    require(contains(rejection([&] { rig.part->vehicleStop(rig.word(marker)); }), "not a RetailVehicle"),
            "a word of a LevelObject that is not a Vehicle");
    // moveTo (OG-273, OG-603): this Vehicle has no scene, so its door dummy +316 (getAbsolutePosition at 0x3023a6,
    // after the Player's GetPosition and before Vehicle::isDoorClear) is NULL. moveToWorldSession runs the body over
    // a Vehicle with door dummies.
    Store::scene(player, std::make_shared<RetailActorScene>(sourceFixture())); // GetPosition (vt+0x30) reads it
    require(isNullDereference([&] { rig.part->moveTo(carWord); }) &&
                contains(rejection([&] { rig.part->moveTo(carWord); }), "0x3023a6: the Vehicle's left door dummy (+316)"),
            "PlayerTest::moveTo dereferences the left door dummy first");

    // ---- before step 9 / step 2
    Rig early;
    require(contains(rejection([&] { early.part->orientTowards({1.f, 0.f, 0.f}); }), "step 9"),
            "no Player before step 9");
    auto *none = new RetailWorldPlayerFrame(RetailWorldPlayerFrameOwners{
        []() -> RetailPlayerObject * { return nullptr; }, []() -> RetailGameObjectManagerLists * { return nullptr; },
        [&]() -> RetailWantedLevelManager & { return early.wanted; }, []() {},
        [&]() -> RetailControlManager & { return *early.controls; }, [&]() -> RetailEventManager & { return early.events; },
        early.camera, {}, early.combat, early.sound, early.random, {}, {}, early.seats, early.files, early.saveSource});
    require(contains(rejection([&] { none->vehicleIsDead(RetailPlayerObjectWord(1)); }), "step 9"),
            "no Player (and so no object words) before step 9");
    delete none;
    // PlayerTest::setVehicle's retype on a NULL s_gom (before GameObjectManager::Setup).
    Rig noGom;
    auto &spawned = noGom.vehicle();
    const auto spawnedWord = noGom.word(spawned);
    auto *withoutGom = new RetailWorldPlayerFrame(RetailWorldPlayerFrameOwners{
        [&]() -> RetailPlayerObject * { return &noGom.player(); },
        []() -> RetailGameObjectManagerLists * { return nullptr; },
        [&]() -> RetailWantedLevelManager & { return noGom.wanted; }, []() {},
        [&]() -> RetailControlManager & { return *noGom.controls; },
        [&]() -> RetailEventManager & { return noGom.events; }, noGom.camera, {}, noGom.combat, noGom.sound,
        noGom.random, {}, {}, noGom.seats, noGom.files, noGom.saveSource});
    require(isNullDereference([&] { withoutGom->retypeUsedVehicle(spawnedWord); }),
            "RemoveGameObjectOfType on a NULL s_gom is the original NULL dereference");
    delete withoutGom;
    std::cout << "owners: wanted, controls, camera, combat, SaveGame, Vehicle rows, strict stops\n";
}

// ------------------------------------------------------------------ OG-255: entering an unnamed spawned car
// The Player's shadow node (Character::bindAnimation's shadow instance): PlayerTest::hideMesh 0x301579 /
// showMesh 0x301595 set its visibility.
struct ShadowAnimationScene final : RetailActorAnimationSceneHost {
    CityScene model;
    RetailActorSceneNode &shadowNode;
    int actor = 1, root = 2, mesh = 4;
    explicit ShadowAnimationScene(RetailActorSceneNode &shadow) : shadowNode(shadow) {
        CityNode n{};
        n.name = "Bip01-node";
        n.parent = -1;
        model.nodes.push_back(n);
        n.name = "shadow-node";
        model.nodes.push_back(n);
    }
    const CityScene &sourceModel() const override { return model; }
    const void *actorInstance() const override { return &actor; }
    void constructAnimator(std::string_view) override {}
    bool hasSharedTimeline() const override { return true; }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &) override {}
    void clearAnimatorTimeline() override {}
    void bindAnimatorToActor() override {}
    void releaseAnimatorReference() override {}
    const void *findNodeByUID(std::string_view uid) override {
        if (uid == "Bip01-node")
            return &root;
        if (uid == "shadow-node")
            return &shadowNode;
        return nullptr;
    }
    void setFirstChildRenderingLayer(const void *, std::int32_t) override {}
    void setColor(const void *, std::uint32_t, std::uint32_t) override {}
    void setMaterialFlag(const void *, std::uint32_t, bool) override {}
    void registerShadow(const void *) override {}
    const void *findMesh() override { return &mesh; }
};
std::vector<CityAnimationClip> shadowClips() {
    std::vector<CityAnimationClip> result;
    for (std::uint32_t i = 0; i < 213; ++i) {
        CityAnimationClip clip{"clip" + std::to_string(i), 101, {}};
        clip.source = CityAnimationSource{i, std::int32_t(i * 1000), std::int32_t(i * 1000 + 101)};
        clip.channels.push_back(
            {{}, CityAnimationTransform::translation, {{0, {0, 0, 0, 0}}, {101, {1, 0, 0, 0}}}, "Bip01-node"});
        result.push_back(std::move(clip));
    }
    return result;
}
// The spawned car's K08 rows (Vehicle::startDriving / stopDriving's sound callees), recorded.
struct CarSounds final : StrictVehicleHost {
    const RetailLevelObject *driving = nullptr;
    std::vector<std::string> log;
    const RetailLevelObject *player() override { return driving; }
    void saveAndStopRadio(RetailVehicle &) override { log.push_back("saveAndStopRadio"); }
    void stopSound(std::int32_t id) override { log.push_back("stopSound " + std::to_string(id)); }
    void stopCarSounds(RetailVehicle &) override { log.push_back("stopCarSounds"); }
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override { log.push_back("updateCarSounds"); }
    void startCarSounds(RetailVehicle &) override { log.push_back("startCarSounds"); }
    RetailTrailManager trails;
    RetailTrailManager &trailManager() override { return trails; }
};

// A traffic car as SpawnGameObject 0x315a15 leaves it: GameObjectManager::Add(object, object +40), then
// `delete[] name; name = 0` (RetailGameObjectManager::spawnGameObject; its CreateGameObjectFromMetatype
// needs the level's metatype records, so the rig adds a constructed Vehicle the same way). GS3DStuff's
// checkVehicleProximity stores it into PlayerTest +312; the enter press runs initDriving(true), the walk
// ends in onTargetReached (+368), and CControlManager::enterCar runs startDriving: Character::setVehicle
// (+188), the used-vehicle retype and +316 (setVehicle 0x301f01 / setLastUsedVehicle 0x301ebd), and
// Vehicle::startDriving. The exit (stopDriving 0x304701) runs until SetPhysicInfo, which reads the
// Vehicle's PhysicAttributes: this car never ran CreateBody (no skinned mesh in the rig), so that read is
// the original NULL dereference.
void enterUnnamedSpawnedCar() {
    Rig rig;
    auto &player = rig.player();
    Store::scene(player, std::make_shared<RetailActorScene>(sourceFixture()));
    auto shadowSource = std::make_shared<RetailActorSceneSource>();
    shadowSource->model.path = "shadow.bdae";
    CityNode shadowRoot{};
    shadowRoot.name = "shadow-root";
    shadowRoot.parent = -1;
    shadowRoot.rotation = {0, 0, 0, 1};
    shadowRoot.scale = {1, 1, 1};
    shadowSource->model.nodes.push_back(shadowRoot);
    shadowSource->model.visualScenes.push_back({"visual", "visual", 0, 1});
    auto shadowScene = std::make_shared<RetailActorScene>(shadowSource);
    ShadowAnimationScene shadowHost(shadowScene->root());
    RetailActorAnimationCatalog catalog(shadowClips());
    RetailActorAnimationBinding binding(catalog, shadowHost, player.movementState().animation,
                                        player.movementState().movementFlags);
    player.attachAnimation(binding, shadowScene->root());

    // The spawned car (never destroyed, as the rig's other Vehicles).
    CarSounds sounds;
    sounds.driving = &player;
    auto &car = rig.object(std::make_shared<RetailVehicle>(rig.level, *rig.world, sounds));
    Store::scene(car, std::make_shared<RetailActorScene>(sourceFixture()));
    constexpr std::int32_t trafficType = 3;
    car.setSpawnType(trafficType);
    rig.gom.addGameObjectOfType(trafficType);
    rig.gom.add(car, car.listSelector());
    require(car.name() == nullptr, "SpawnGameObject deleted the spawned car's name");

    // The K06 part over the same Player (RetailWorldPlayerHost's K06 owner).
    RetailWorldVehicleAttributes attributes(
        RetailWorldVehicleAttributesOwners{[&]() { return rig.terrain.get(); }, *rig.world});
    RetailWorldPlayerVehicle vehiclePart(
        RetailWorldPlayerVehicleOwners{[&]() -> RetailPlayerObject * { return &player; }, attributes, sounds});
    PlayerHost::Enter enter;
    enter.vehicle = &vehiclePart;
    rig.playerHost.enter = &enter;

    // GS3DStuff::update's checkVehicleProximity: +312 = the nearest car (by identity).
    const auto carWord = player.objectWords().word(car);
    enter.car = carWord;
    player.scriptState().nearVehicle = carWord;
    require(!player.hasVehicleWord() && !player.lastUsedVehicle, "on foot before the enter press");

    // COnFootControlHandler::handleEnterCarPressed: initDriving(true). +368 = +312, then
    // cameraGoBehind(+368) and the touch inputs off.
    player.initDriving(true);
    require(player.scriptState().moveToTarget == carWord, "initDriving: +368 = +312 (the spawned car)");
    require(enter.trace == std::vector<std::string>{"cameraGoBehind car", "setTouchScreenInputs 0"},
            "initDriving's callees: " + join(enter.trace));
    // PlayerTest::Update's +368 row (vehicleIsDead on the walk target) resolves the spawned car.
    require(!rig.part->vehicleIsDead(player.scriptState().moveToTarget), "Vehicle::isDead of the +368 car");

    // CControlManager::enterCar -> startDriving.
    enter.trace.clear();
    const auto typeBefore = rig.gom.typeCount(trafficType), elevenBefore = rig.gom.typeCount(11);
    player.startDriving();
    const auto ambient = std::to_string(player.getAmbientSound());
    require(enter.trace == std::vector<std::string>{"stopSound " + ambient, "raisePlayerEvent 9",
                                                    "vehicleStartDriving car", "setTouchScreenInputs 1",
                                                    "playerDrives car"},
            "startDriving's callees: " + join(enter.trace));
    require(player.hasVehicleWord() && player.lastUsedVehicle == carWord,
            "Character::setVehicle: +188 and +316 hold the spawned car");
    require(car.getSpawnType() == 11 && rig.gom.typeCount(trafficType) == typeBefore - 1 &&
                rig.gom.typeCount(11) == elevenBefore + 1,
            "PlayerTest::setVehicle retypes the newly used car (RemoveGameObjectOfType, AddGameObjectOfType(11))");
    require((car.driveFlags() & 0x10u) && !(car.flags() & 4u) && sounds.log == std::vector<std::string>{"startCarSounds"},
            "Vehicle::startDriving on the spawned car");
    require((player.movementState().movementFlags & 0x800u) && !shadowScene->root().visible(),
            "PlayerTest::hideMesh");
    // PlayerTest::getVehicle 0x301231: the +188 word reaches the K20 seat owner with the spawned car.
    enter.trace.clear();
    rig.seatAsked = nullptr;
    require(contains(rejection([&] { (void)player.getVehicle(); }), "gave no seat") && rig.seatAsked == &car &&
                enter.trace == std::vector<std::string>{"vehicleObject car"},
            "getVehicle resolves the spawned car through the K20 seat owner");
    // Character::setVehicle(seat) by identity: the seat's car is the same word.
    Seat seat;
    rig.seats.answer = &car;
    require(rig.part->vehicleWord(&seat) == carWord, "the seat's Vehicle is the Player's word of the spawned car");
    // updateCarInteraction's switchAnim seats the Player: Vehicle::setDriver(Player) 0x308e49 (K06).
    vehiclePart.setDriverToPlayer(carWord);
    require(car.driverObject() == &player, "Vehicle::setDriver(Player) on the spawned car");
    // A second enter of the same car does not retype it again (+316 == the new Vehicle).
    player.setVehicleWord(carWord);
    require(car.getSpawnType() == 11 && rig.gom.typeCount(11) == elevenBefore + 1, "no second retype");

    // The exit: stopDriving(exitDoor, left) up to SetPhysicInfo.
    enter.trace.clear();
    sounds.log.clear();
    const auto exit = rejection([&] { player.stopDriving(RetailPlayerCarState::exitDoor, true); });
    require(enter.trace == std::vector<std::string>{"playSound " + ambient + " loop", "areBlockingCommandsSkipped",
                                                    "positionInVehicle left", "rotateSceneToVehicle car",
                                                    "vehicleStopDriving car", "lockControls",
                                                    "copyVehiclePhysicInfo car"},
            "stopDriving's callees: " + join(enter.trace));
    require(sounds.log == std::vector<std::string>{"saveAndStopRadio", "stopSound 123", "stopSound 106",
                                                   "stopCarSounds", "updateCarSounds"} &&
                !(car.driveFlags() & 0x10u) && (car.flags() & 4u),
            "Vehicle::stopDriving on the spawned car (the Player was its driver)");
    require(!(player.movementState().movementFlags & 0x800u) && shadowScene->root().visible(), "PlayerTest::showMesh");
    require(car.physicAttributesObject() == nullptr && !exit.empty(),
            "SetPhysicInfo of a car without PhysicAttributes stops the exit: " + exit);
    // PlayerTest::finishedStopDriving's setVehicle(NULL): the +188 store only (0x301f16), +316 stays.
    player.setVehicleWord({});
    require(!player.hasVehicleWord() && player.lastUsedVehicle == carWord, "setVehicle(NULL) keeps +316");
    rig.playerHost.enter = nullptr;
    std::cout << "enterUnnamedSpawnedCar: initDriving, startDriving, stopDriving over K05 / K06 by identity\n";
}

// ------------------------------------------------------------------ OG-603: PlayerTest::moveTo in the world session
// A Vehicle through Vehicle::Load's non-pooled scene block (RetailVehicle::loadUnpooledScene: the door dummies
// dummy_door_front_left-node / _right-node at +316 / +320), placed at (1000, 2000, 0) cm with its doors at
// (+-150, 0, 50) cm and a yawed left door; the Player with a bound animation (setAnim's clips), its scene, its
// physics body and context 1 (getSpecificAnimation 165 -> 36, 188 -> 39). PlayerTest::moveTo runs through the
// K05 part (RetailWorldPlayerFrame::moveTo -> RetailPlayerObject::moveToVehicle, the one RetailPlayer::moveTo body)
// and PlayerTest::Update's block through RetailPlayerObject::updateMoveTo (RetailPlayer::updateMoveTo).
struct DoorAnimator final : RetailActorSceneAnimator {
    void onBind(RetailActorSceneNode &) override {}
    void onUnbind(RetailActorSceneNode &) noexcept override {}
    void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
};
// The K08 rows of Vehicle::Load's non-pooled block (RetailVehicle::loadUnpooledScene).
struct DoorCarHost final : StrictVehicleHost {
    int repairTexture = 0, damageTexture = 0;
    std::vector<std::shared_ptr<RetailActorSceneAnimator>> animators;
    void *rootRecord(RetailActorScene &) override { return nullptr; }
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &) override {
        animators.push_back(std::make_shared<DoorAnimator>());
        return animators.back();
    }
    const void *texture(const std::string &name) override {
        return name == "./car_texture.tga" ? &repairTexture : &damageTexture;
    }
};
CityNode sceneNodeFixture(const char *name, std::int32_t parent, const std::array<float, 3> &at,
                          const std::array<float, 4> &rotation = {0, 0, 0, 1}) {
    CityNode n{};
    n.name = name;
    n.parent = parent;
    n.translation = at;
    n.rotation = rotation;
    n.scale = {1, 1, 1};
    return n;
}
std::shared_ptr<const RetailActorSceneSource> doorCarSource() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "og603_car.bdae";
    // The left door dummy is yawed 90 degrees (quaternion (0, 0, sin 45, cos 45)): its absolute row 1 is not the
    // car's.
    const float h = 0.70710677f;
    m.nodes = {sceneNodeFixture("car_body-node", -1, {0, 0, 0}),
               sceneNodeFixture("dummy_door_front_left-node", 0, {150, 0, 50}, {0, 0, h, h}),
               sceneNodeFixture("dummy_door_front_right-node", 0, {-150, 0, 50}),
               sceneNodeFixture("shadow-node", -1, {0, 0, 0}), sceneNodeFixture("shadow-child", 3, {0, 0, 0})};
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}
// The Player's AnimationInfo: the 213 clips over a scene with a real Bip01-node (setAnim's root bone read).
struct WalkAnimationScene final : RetailActorAnimationSceneHost {
    CityScene model;
    RetailActorScene &nodes;
    int actor = 1, mesh = 4;
    explicit WalkAnimationScene(RetailActorScene &scene) : nodes(scene) {
        model.nodes = {sceneNodeFixture("Bip01-node", -1, {0, 0, 0}), sceneNodeFixture("shadow-node", -1, {0, 0, 0})};
    }
    const CityScene &sourceModel() const override { return model; }
    const void *actorInstance() const override { return &actor; }
    void constructAnimator(std::string_view) override {}
    bool hasSharedTimeline() const override { return true; }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &) override {}
    void clearAnimatorTimeline() override {}
    void bindAnimatorToActor() override {}
    void releaseAnimatorReference() override {}
    const void *findNodeByUID(std::string_view uid) override { return nodes.root().findUid(uid); }
    void setFirstChildRenderingLayer(const void *, std::int32_t) override {}
    void setColor(const void *, std::uint32_t, std::uint32_t) override {}
    void setMaterialFlag(const void *, std::uint32_t, bool) override {}
    void registerShadow(const void *) override {}
    const void *findMesh() override { return &mesh; }
};
b2Body *doorObstacle(b2World &world, float xCm, float yCm) {
    b2BodyDef def;
    def.position.Set(xCm / 100.0f, yCm / 100.0f);
    b2Body *body = world.CreateBody(&def);
    b2PolygonDef box;
    box.SetAsBox(0.05f, 0.05f); // categoryBits 1, maskBits 0xffff: a solid shape on both diagonals
    body->CreateShape(&box);
    return body;
}
std::array<float, 3> row(const RetailSceneMatrix &m, std::size_t first) { return {m[first], m[first + 1], m[first + 2]}; }

struct DoorWalk {
    Rig rig;
    TestPlayer &player;
    DoorCarHost carHost;
    std::shared_ptr<RetailActorScene> carScene = std::make_shared<RetailActorScene>(doorCarSource());
    RetailVehicle &car;
    RetailPlayerObjectWord carWord;
    std::shared_ptr<RetailActorScene> walkScene;
    std::unique_ptr<WalkAnimationScene> walkHost;
    RetailActorAnimationCatalog catalog{shadowClips()};
    std::unique_ptr<RetailActorAnimationBinding> binding;
    PlayerHost::Enter enter;

    DoorWalk()
        : player(rig.player()), car(rig.object(std::make_shared<RetailVehicle>(rig.level, *rig.world, carHost))) {
        Store::scene(car, carScene);
        car.loadUnpooledScene(*carScene); // Vehicle::Load 0x3101d6..: +316 / +320
        carScene->root().setPosition({1000.f, 2000.f, 0.f});
        carScene->root().updateAbsolutePosition(true);
        carWord = rig.word(car);
        Store::scene(player, std::make_shared<RetailActorScene>(sourceFixture()));
        auto source = std::make_shared<RetailActorSceneSource>();
        source->model.path = "og603_walk.bdae";
        source->model.nodes = {sceneNodeFixture("Bip01-node", -1, {0, 0, 0}),
                               sceneNodeFixture("shadow-node", -1, {0, 0, 0})};
        source->model.visualScenes.push_back({"visual", "visual", 0, 2});
        walkScene = std::make_shared<RetailActorScene>(source);
        walkHost = std::make_unique<WalkAnimationScene>(*walkScene);
        binding = std::make_unique<RetailActorAnimationBinding>(catalog, *walkHost, player.movementState().animation,
                                                                player.movementState().movementFlags);
        player.attachAnimation(*binding, *walkScene->root().findUid("shadow-node"));
        player.setAnimationContext(1);
        player.right = RetailActorHeadingPoint{1.f, 0.f, 0.f};
        player.front = RetailActorHeadingPoint{0.f, 1.f, 0.f};
        player.unknown336 = 0.f; // orientTowards turns by dot * 700 * unknown336 degrees: no turn
        enter.car = carWord;
        rig.playerHost.enter = &enter;
    }
    ~DoorWalk() { rig.playerHost.enter = nullptr; }
    void stand(float x, float y) { player.setPosition({x, y, 0.f}); }
};

void moveToWorldSession() {
    {
        auto walk = std::make_unique<DoorWalk>(); // on the heap: a Rig per case (the Debug stack)
        auto &w = *walk;
        const auto &pooled = w.car.pooledScene();
        require(pooled.leftDoor && pooled.rightDoor, "Vehicle::Load's non-pooled block bound +316 / +320");
        // ---- the door reads (RetailPlayerMoveToDoors) over the real Vehicle
        // vt+0xb8: the absolute translation (car (1000, 2000, 0) + door (+-150, 0, 50)).
        require(w.rig.part->doorPosition(w.carWord, RetailPlayerDoor::left) == std::array<float, 3>{1150.f, 2000.f, 50.f} &&
                    w.rig.part->doorPosition(w.carWord, RetailPlayerDoor::right) ==
                        std::array<float, 3>{850.f, 2000.f, 50.f},
                "doorPosition: ISceneNode::getAbsolutePosition of +316 / +320");
        // vt+0x38: elements 4..6 of the absolute matrix (the yawed left door's row 1 differs from the right's).
        const auto leftFront = w.rig.part->doorFront(w.carWord, RetailPlayerDoor::left);
        const auto rightFront = w.rig.part->doorFront(w.carWord, RetailPlayerDoor::right);
        require(leftFront == row(pooled.leftDoor->absolute(), 4) && rightFront == row(pooled.rightDoor->absolute(), 4) &&
                    rightFront == std::array<float, 3>{0.f, 1.f, 0.f} && std::fabs(leftFront[0]) > 0.99f &&
                    std::fabs(leftFront[1]) < 1e-6f,
                "doorFront: getAbsoluteTransformation elements 4, 5, 6");
        require(w.rig.part->isDoorClear(w.carWord, true) && w.rig.part->isDoorClear(w.carWord, false),
                "isDoorClear: nothing near either door");
        // The Player's own body (PlayerTest +184) at the left door is the ignored body: still clear.
        w.stand(1160.f, 2000.f);
        require(w.player.characterPhysics() && w.player.characterPhysics()->actor().body(), "the Player's body");
        require(w.rig.part->isDoorClear(w.carWord, true), "isDoorClear(left, +184): the Player's own body is ignored");
        b2Body *box = doorObstacle(*w.rig.world, 1150.f, 2000.f);
        require(!w.rig.part->isDoorClear(w.carWord, true) && w.rig.part->isDoorClear(w.carWord, false),
                "isDoorClear: a box on the left door blocks only the left door");
        w.rig.world->DestroyBody(box);
        require(isNullDereference([&] { w.rig.part->doorPosition({}, RetailPlayerDoor::left); }),
                "a door read of the empty word is the NULL Vehicle&");
    }
    {
        // ---- far: the nearer clear door (left, 550 cm) is chosen; anim 188 (-> 39), destination, orientTowards,
        // facing; returns 0.
        auto walk = std::make_unique<DoorWalk>(); // on the heap: a Rig per case (the Debug stack)
        auto &w = *walk;
        w.stand(1700.f, 2000.f);
        w.player.movementState().adjustedDestinationCm = {1700.f, 2100.f, 0.f};
        w.player.facing = {9.f, 9.f, 9.f};
        require(!w.rig.part->moveTo(w.carWord), "far: PlayerTest::moveTo returns 0");
        require(w.player.carState().door == RetailPlayerDoor::left, "far: +324 = the nearer clear door (+316)");
        require(w.player.movementState().destinationCm == std::array<float, 3>{1150.f, 2000.f, 50.f},
                "far: destination (+0x60) = the chosen door's absolute position");
        require(w.player.currentAnimationId() == 39, "far: setAnim(getSpecificAnimation(188)) in context 1");
        require(w.player.facing == std::array<float, 3>{0.f, 1.f, 0.f}, "far: facing (+0x3c) = GetFront()");
        require(w.enter.trace.empty(), "far: no initDriving: " + join(w.enter.trace));
        // The left door blocked: the right door (850 cm away) is chosen.
        b2Body *box = doorObstacle(*w.rig.world, 1150.f, 2000.f);
        require(!w.rig.part->moveTo(w.carWord) && w.player.carState().door == RetailPlayerDoor::right &&
                    w.player.movementState().destinationCm == std::array<float, 3>{850.f, 2000.f, 50.f},
                "far, left blocked: +324 = +320 and its position");
        w.rig.world->DestroyBody(box);
    }
    {
        // ---- near (10 cm from the left door, the Player's body on it): anim 165 (-> 36), orientTowards(-front of
        // the door): GetRight . normalize(-front) = 0 here, so it returns 1.
        auto walk = std::make_unique<DoorWalk>(); // on the heap: a Rig per case (the Debug stack)
        auto &w = *walk;
        w.stand(1160.f, 2000.f);
        const auto front = w.rig.part->doorFront(w.carWord, RetailPlayerDoor::left);
        w.player.right = RetailActorHeadingPoint{-front[1], front[0], 0.f}; // perpendicular to the door's row 1
        require(w.rig.part->moveTo(w.carWord), "near: PlayerTest::moveTo returns orientTowards' 1");
        require(w.player.carState().door == RetailPlayerDoor::left && w.player.currentAnimationId() == 36,
                "near: +324 = +316 (its own body ignored by isDoorClear), setAnim(getSpecificAnimation(165))");
        w.player.right = RetailActorHeadingPoint{front[0], front[1], front[2]};
        require(!w.rig.part->moveTo(w.carWord), "near, facing the door's row 1: orientTowards returns 0");
    }
    {
        // ---- no clear door: initDriving(true) with an empty +368 stores +368 = +312, cameraGoBehind, touch off.
        auto walk = std::make_unique<DoorWalk>(); // on the heap: a Rig per case (the Debug stack)
        auto &w = *walk;
        w.stand(1700.f, 2000.f);
        w.player.scriptState().nearVehicle = w.carWord;
        b2Body *left = doorObstacle(*w.rig.world, 1150.f, 2000.f);
        b2Body *right = doorObstacle(*w.rig.world, 850.f, 2000.f);
        require(!w.rig.part->moveTo(w.carWord), "no clear door: returns 0");
        require(w.player.carState().unknown377 && w.player.scriptState().moveToTarget == w.carWord &&
                    w.enter.trace == std::vector<std::string>{"cameraGoBehind car", "setTouchScreenInputs 0"},
                "no clear door: initDriving(true): " + join(w.enter.trace));
        w.rig.world->DestroyBody(left);
        w.rig.world->DestroyBody(right);
    }
    {
        // ---- PlayerTest::Update's block (RetailPlayerObject::updateMoveTo) over the world session's rows.
        auto walk = std::make_unique<DoorWalk>(); // on the heap: a Rig per case (the Debug stack)
        auto &w = *walk;
        std::vector<std::string> events;
        Receiver receiver;
        receiver.log = &events;
        receiver.vehicle = &w.car;
        w.rig.events.attach(19, &receiver);
        w.stand(1700.f, 2000.f);
        w.player.scriptState().nearVehicle = w.carWord;
        w.player.scriptState().moveToTarget = w.carWord;
        w.player.movementState().movementFlags &= ~0x1000u;
        w.player.updateMoveTo();
        require(events == std::vector<std::string>{"raise id=19 +8=10 +12=vehicle"} &&
                    (w.player.movementState().movementFlags & 0x1000u) &&
                    w.player.scriptState().moveToTarget == w.carWord &&
                    w.player.carState().door == RetailPlayerDoor::left && w.player.currentAnimationId() == 39,
                "block, far frame: EvNPCVehicle(10, +312) once, flags240 |= 0x1000, moveTo walks to +316");
        w.player.updateMoveTo();
        require(events.size() == 1, "block: EvNPCVehicle only while 0x1000 is clear");
        // Arrival: onTargetReached 0x3017b1 stores +356 = 0, then hides the weapon (getWeapon()->hide). This rig's
        // Player never ran switchContext, so getWeapon's WeaponManager table read is the explicit out-of-range stop
        // (RetailWeaponManager::checked): the arrival frame ends there, +368 still set.
        w.stand(1160.f, 2000.f);
        const auto front = w.rig.part->doorFront(w.carWord, RetailPlayerDoor::left);
        w.player.right = RetailActorHeadingPoint{-front[1], front[0], 0.f};
        w.player.carState().combatMode = true;
        const auto arrival = rejection([&] { w.player.updateMoveTo(); });
        require(contains(arrival, "WeaponManager context outside 0..1") &&
                    !w.player.carState().combatMode && w.player.scriptState().moveToTarget == w.carWord,
                "block, arrival: moveTo returns 1, onTargetReached runs (+356 = 0, then Weapon::hide): " + arrival);
        // A dead +368: onTargetCancelled (PlayerTest::Stop, touch inputs on, +368 = 0, 0x1000 cleared).
        w.car.setHealth(0); // Vehicle::isDead 0x307b71: +920 <= 0
        w.enter.trace.clear();
        w.player.updateMoveTo();
        require(!w.player.scriptState().moveToTarget && !(w.player.movementState().movementFlags & 0x1000u) &&
                    w.enter.trace == std::vector<std::string>{"setTouchScreenInputs 1"},
                "block, dead car: onTargetCancelled: " + join(w.enter.trace));
        w.rig.events.detach(19, &receiver);
    }
    std::cout << "moveToWorldSession: door reads, far / near / blocked / no door, the Update block\n";
}
} // namespace

int main() {
    try {
        orientTowards();
        onObjectKilled();
        vehicleBookkeeping();
        owners();
        enterUnnamedSpawnedCar();
        moveToWorldSession();
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "world_host_player_frame: " << checks << " checks passed\n";
    return 0;
}
