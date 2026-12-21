// OG-214 (K26): RetailWorldControlsDrive, the driving / vehicle / radio callees of the control code
// (world_host_controls_drive.h). world_host_controls_drive_original.inc is the original ARM code run under
// unicorn (port/build/reviews/OG-214/og214_oracle.py): Vehicle::accelerate 0x307d31 / brake 0x307d49 / turn
// 0x307d61, CDrivingControlHandler::onEvent 0x32da91 (the K26 callees it reaches and the Vehicle words
// afterwards) and CControlManager::enterCar 0x32d38d's radio statements.
//
// The test drives the part over a native RetailVehicle (resolved as production does: a K25 identity's name, the
// K04 RetailPlayerObjectHost::vehicleObject, the K20 seat), a native RetailAudio and PhysicAttributes::s_world,
// and replays the onEvent rows through the native RetailDrivingControlHandler (retail_controls.h) whose
// RetailControlHost forwards its K26 rows to the part. It also checks the explicit-throw boundaries
// (the CHudManager radio toggle, an unbound Vehicle::shoot owner (OG-276), NULL doors, NULL / unknown identities, an
// unbound Player host).
#include "world_host_controls_drive.h"

#include "city_assets.h"
#include "city_vehicle_physics.h"
#include "retail_actor_graph.h"
#include "retail_audio.h"
#include "retail_controls.h"
#include "retail_height.h"
#include "retail_hud.h"
#include "retail_player_object.h"
#include "retail_player_test_words.h"
#include "retail_radio.h"
#include "retail_randomizer.h"
#include "retail_vehicle.h"
#include "retail_world_load.h"
#include "world_host_spawn.h"
#include "world_session_strict_hosts.h"

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_controls_drive_original.inc"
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
template <class F> void rejects(F f, const char *needle, const std::string &what) {
    const auto message = rejection(f);
    require(!message.empty() && message.find(needle) != std::string::npos, what + " (got: " + message + ")");
}
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
float fromBits(std::uint32_t value) {
    float out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
std::vector<std::string> section(const std::string &name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (name == l.section)
            out.emplace_back(l.line);
    require(!out.empty(), "no oracle rows for " + name);
    return out;
}
std::string join(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &l : lines)
        out += "    " + l + "\n";
    return out;
}
void compare(const std::string &name, const std::vector<std::string> &expected, const std::vector<std::string> &port) {
    if (expected != port)
        throw std::runtime_error("K26 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
    checks += port.size();
}

// ---- LevelObject world (genuine owners, test-owned lock / highlight / lifetime), as tests/world_host_npc_vehicle.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K26 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K26 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

// The Character +188 object of the vehicle name (what RetailPlayerObjectHost::vehicleObject answers).
struct CarObject final : RetailCharacterVehicle {
    void setDriver(RetailCharacter *) override { throw std::logic_error("CarObject::setDriver"); }
    bool isLowVehicle() override { throw std::logic_error("CarObject::isLowVehicle"); }
    std::int32_t seatedAnimation() override { throw std::logic_error("CarObject::seatedAnimation"); }
    RetailActorHeadingPoint getPosition() override { throw std::logic_error("CarObject::getPosition"); }
    RetailActorHeadingPoint getRight() override { throw std::logic_error("CarObject::getRight"); }
    RetailActorHeadingPoint getFront() override { throw std::logic_error("CarObject::getFront"); }
    RetailSceneMatrix absoluteTransformation() override { throw std::logic_error("CarObject::absoluteTransformation"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { throw std::logic_error("CarObject::leftDoor"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { throw std::logic_error("CarObject::rightDoor"); }
    RetailLevelObject *driver() override { throw std::logic_error("CarObject::driver"); }
};
// K04: the object word resolver (only the word of "car01" holds a Vehicle).
struct PlayerHost final : StrictPlayerObjectHost {
    std::shared_ptr<CarObject> car = std::make_shared<CarObject>();
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord word) override {
        return word == testWord("car01") ? car : nullptr;
    }
};
// K20: the RetailVehicle behind the Character +188 object.
struct Seats final : RetailSpawnSeatVehicles {
    RetailCharacterVehicle *seat = nullptr;
    RetailVehicle *target = nullptr;
    RetailVehicle &vehicle(RetailCharacterVehicle &s) override {
        if (&s != seat)
            throw std::logic_error("Seats: not the K04 object of car01");
        return *target;
    }
};
// GLMediaPlayer endpoints (recorded).
struct Media final : RetailMediaBackend {
    std::vector<std::string> rows;
    void playBig(unsigned id, float volume, bool loop) override {
        rows.push_back(fmt("playBig %u %08x %d", id, bits(volume), loop ? 1 : 0));
    }
    void setVolumeBig(unsigned id, float volume) override { rows.push_back(fmt("setVolumeBig %u %08x", id, bits(volume))); }
    void stopBig(unsigned id) override { rows.push_back(fmt("stopBig %u", id)); }
    void stopAll() override { rows.push_back("stopAll"); }
    void setPitch(unsigned, float) override { throw std::logic_error("the Android SoundManager has no pitch"); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};
std::vector<std::string> soundNames() {
    std::vector<std::string> names;
    for (int id = 0; id < 274; ++id)
        names.push_back(fmt(id < 53 ? "m_track_%03d_wav" : "sfx_%03d_wav", id));
    return names;
}
RadioCatalog radioCatalog() {
    RadioCatalog catalog;
    for (std::uint32_t station = 0; station < 5; ++station)
        catalog.stations.push_back(RadioStationTracks{{17 + station}, {20 + station, 30 + station}, station});
    catalog.ads = {40, 41};
    return catalog;
}
struct Sound {
    Media *media;
    RetailAudio audio;
    RetailIrrlichtRandomizer random;
    Sound() : Sound(std::make_unique<Media>()) {}
    explicit Sound(std::unique_ptr<Media> backend) : media(backend.get()), audio(soundNames(), std::move(backend)) {
        audio.attachRadio(radioCatalog(), random);
    }
    std::string state() const {
        return fmt("flags %u radioTrack %d radioStation %d", audio.managerFlags(), audio.radioTrackId(),
                   audio.radioStationIndex());
    }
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
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked Vehicle
    StrictVehicleHost vehicleHost;
    RetailVehicle *car = nullptr; // leaked: its destructor reaches the strict K08 host
    PlayerHost playerHost;
    Seats seats;
    Sound sound;
    bool hostBound = true;
    std::vector<RetailPlayerObjectWord> objectWords{testWord("car01"), testWord("gone")}; // identity i + 1 (K25)
    RetailWorldControlsDriveOwners owners() {
        return RetailWorldControlsDriveOwners{
        [this](RetailControlObject id) -> RetailPlayerObjectWord {
            if (id == 0)
                throw std::logic_error("RetailWorldControlsFoot: the NULL Vehicle (original NULL dereference).");
            if (id > objectWords.size())
                throw std::logic_error("RetailWorldControlsFoot: control object " + std::to_string(id) +
                                       " is not a PlayerTest::getVehicle identity of this world.");
            return objectWords[static_cast<std::size_t>(id - 1)];
        },
        [this]() -> RetailPlayerObjectHost * { return hostBound ? &playerHost : nullptr; }, seats, sound.audio};
    }
    RetailWorldControlsDrive drive{owners()};

    Rig() {
        tables.setup();
        car = new RetailVehicle(level, *world, vehicleHost);
        seats.seat = playerHost.car.get();
        seats.target = car;
    }
    // The oracle's Vehicle words before a case: +360 0.5, +356 0.25, +336 1 / +340 0.75, +984..+992 sentinels,
    // +344 flags (stored last: the setters write it).
    void prime(std::uint32_t flags) {
        car->brake(0.5f);
        car->accelerate(0.25f);
        car->turn(true, 0.75f);
        car->setScriptedControls(0.125f, -3.5f, 7.0f);
        car->aiFlags() = flags;
    }
    std::string words() const {
        const auto s = car->state();
        return fmt("= flags 0x%x +336 %d +340 %08x +356 %08x +360 %08x +984 %08x +988 %08x +992 %08x", car->driveFlags(),
                   car->steeringLeft() ? 1 : 0, bits(car->steeringAmount()), bits(s.accelerationAmount),
                   bits(s.brakeAmount), bits(s.scriptedControls[0]), bits(s.scriptedControls[1]),
                   bits(s.scriptedControls[2]));
    }
};
std::unique_ptr<Rig> rig() { return std::make_unique<Rig>(); }

// The control code's RetailControlHost for the onEvent rows: the K26 rows forward to the part (recording the
// ones the oracle records at the same point); the K25 / K44 rows the driving handler reaches are recorded.
struct Host final : RetailControlHost {
    RetailWorldControlsDrive &drive;
    std::vector<std::string> log;
    // OG-527: the oracle's canGoToPoint answers (left, right) for the car button rows; unset, the rows run
    // retailDrivingDoorCanExit on the rig's Vehicle (whose doors are NULL).
    std::optional<std::array<bool, 2>> doors;
    explicit Host(RetailWorldControlsDrive &d) : drive(d) {}
    [[noreturn]] static void notReached(const char *what) { throw std::logic_error(std::string("not reached: ") + what); }
    // ---- K44 / K25 rows the driving handler reads
    bool inCinematic() override { return false; }
    bool raceStarting() override { return false; }
    RetailControlObject playerVehicle() override {
        log.push_back("getVehicle");
        return 1;
    }
    void cameraUpdateUpVector(float angle) override { log.push_back(fmt("updateUpVector %08x", bits(angle))); }
    void stopDriving(std::int32_t state, bool left) override { log.push_back(fmt("stopDriving %d %d", state, left ? 1 : 0)); }
    std::int32_t orientation() override { return 0; }
    // ---- K26
    void setRadioToggle(bool toggled) override { drive.setRadioToggle(toggled); }
    bool radioToggleToggled() override { return drive.radioToggleToggled(); }
    bool vehicleRadioOn(RetailControlObject v) override { return drive.vehicleRadioOn(v); }
    void setVehicleRadioOn(RetailControlObject v, bool on) override { drive.setVehicleRadioOn(v, on); }
    void vehicleAccelerate(RetailControlObject v, float a) override { drive.vehicleAccelerate(v, a); }
    void vehicleBrake(RetailControlObject v, float a) override { drive.vehicleBrake(v, a); }
    void vehicleTurn(RetailControlObject v, bool p, float a) override { drive.vehicleTurn(v, p, a); }
    void vehicleShoot(RetailControlObject v) override {
        log.push_back("Vehicle::shoot");
        drive.vehicleShoot(v);
    }
    void setVehicleControl(RetailControlObject v, std::int32_t i, float value) override { drive.setVehicleControl(v, i, value); }
    bool vehicleExitBlocked(RetailControlObject v) override { return drive.vehicleExitBlocked(v); }
    bool vehicleCanExit(RetailControlObject v, bool left) override {
        log.push_back(left ? "canGoToPoint left" : "canGoToPoint right");
        if (doors) {
            require(v == 1, "the door test asks the handler's +8 Vehicle");
            return (*doors)[left ? 0 : 1];
        }
        return drive.vehicleCanExit(v, left);
    }
    void playRadio(std::int32_t station) override {
        log.push_back(fmt("playRadio %d", station));
        drive.playRadio(station);
    }
    void stopRadio() override {
        log.push_back("stopRadio");
        drive.stopRadio();
    }
    void nextRadioStation() override {
        log.push_back("nextRadioStation");
        drive.nextRadioStation();
    }
    // ---- not reached by these rows
    bool tutorialsEnabled() override { notReached("tutorialsEnabled"); }
    void skipCutscene() override { notReached("skipCutscene"); }
    std::uint32_t realTime() override { notReached("realTime"); }
    bool playerExists() override { notReached("playerExists"); }
    std::uint32_t playerFlags240() override { notReached("playerFlags240"); }
    std::int32_t playerHealth() override { notReached("playerHealth"); }
    bool playerIsDown() override { notReached("playerIsDown"); }
    bool playerTargetLocked() override { notReached("playerTargetLocked"); }
    bool playerCombatMode() override { notReached("playerCombatMode"); }
    void setPlayerCombatMode(bool) override { notReached("setPlayerCombatMode"); }
    std::int32_t playerWeaponType() override { notReached("playerWeaponType"); }
    std::int32_t currentWeaponType() override { notReached("currentWeaponType"); }
    void goFromCombatToIdle() override { notReached("goFromCombatToIdle"); }
    void goToCombatIdle() override { notReached("goToCombatIdle"); }
    void startDriving() override { notReached("startDriving"); }
    void setMovementKey(std::int32_t, bool) override { notReached("setMovementKey"); }
    void stopMoving(bool) override { notReached("stopMoving"); }
    void resumeAttacking() override { notReached("resumeAttacking"); }
    void move(float, float) override { notReached("move"); }
    void attack(bool) override { notReached("attack"); }
    void toggleLock() override { notReached("toggleLock"); }
    void initDriving(bool) override { notReached("initDriving"); }
    void switchWeapon(bool) override { notReached("switchWeapon"); }
    bool hasClosestShop() override { notReached("hasClosestShop"); }
    void triggerClosestShop() override { notReached("triggerClosestShop"); }
    // OG-527: the no-door exit 0x32e20c.. is one K25 row (RetailWorldControlsFoot::exitVehicleToSidewalk, whose
    // first statement is stopDriving(MovingOut 7, true) 0x32e216; world_host_controls_foot replays the rest).
    void exitVehicleToSidewalk(RetailControlObject v) override {
        if (!doors)
            notReached("exitVehicleToSidewalk");
        require(v == 1, "the no-door exit takes the handler's +8 Vehicle");
        log.push_back("exitVehicleToSidewalk");
    }
    void rotatePlayer(float) override { notReached("rotatePlayer"); }
    void hudWalking() override { notReached("hudWalking"); }
    void hudDriving() override { notReached("hudDriving"); }
    void hudSniping() override { notReached("hudSniping"); }
    void minimapFollow(RetailControlCameraTarget) override { notReached("minimapFollow"); }
    void cameraEnterMode(std::int32_t, RetailControlCameraTarget, float, std::int32_t) override {
        notReached("cameraEnterMode");
    }
    void fpsZoom(std::int32_t) override { notReached("fpsZoom"); }
    void fpsIncVerticalAngle(float) override { notReached("fpsIncVerticalAngle"); }
    void pauseAllSounds() override { notReached("pauseAllSounds"); }
    void pushInGameMenu() override { notReached("pushInGameMenu"); }
    void setTutorialIds(std::int32_t, std::int32_t) override { notReached("setTutorialIds"); }
    std::int32_t menuDepth() override { notReached("menuDepth"); }
    void popAllMenus(bool) override { notReached("popAllMenus"); }
    void pushMenu(const char *, bool) override { notReached("pushMenu"); }
    void debugKey(RetailControlHandlerKind, std::int32_t, bool) override { notReached("debugKey"); }
};

// One onEvent case through the native driving handler: activate (vehicle = playerVehicle()), the event, and the
// rows the oracle records (an exception ends the case; its message is returned).
struct HandlerCase {
    std::vector<std::string> rows;
    std::string thrown;
};
HandlerCase runHandler(Rig &r, std::uint32_t flags, const RetailEvent &event,
                       std::optional<std::array<bool, 2>> doors = std::nullopt) {
    Host host(r.drive);
    host.doors = doors;
    RetailEventManager events;
    RetailControlManager manager(host, events);
    manager.driving().activate();
    host.log.clear();
    r.prime(flags);
    HandlerCase out;
    try {
        manager.driving().onEvent(event, events);
    } catch (const std::exception &e) {
        out.thrown = e.what();
    }
    out.rows = host.log;
    out.rows.push_back(r.words());
    manager.driving().deactivate();
    return out;
}

// ------------------------------------------------------------------ Vehicle::accelerate / brake / turn
void setterRows() {
    for (std::uint32_t flags : {0u, 1u, 2u, 3u, 4u, 0x800000u, 0xffffffffu, 0x10000006u})
        for (float amount : {0.0f, 1.0f, 0.375f, -0.5f}) {
            for (const char *name : {"accelerate", "brake"}) {
                auto r = rig();
                r->prime(flags);
                if (std::strcmp(name, "accelerate") == 0)
                    r->drive.vehicleAccelerate(1, amount);
                else
                    r->drive.vehicleBrake(1, amount);
                const auto sec = fmt("%s flags=0x%x amount=%08x", name, flags, bits(amount));
                compare(sec, section(sec), {r->words()});
            }
            for (int positive : {0, 1}) {
                auto r = rig();
                r->prime(flags);
                r->drive.vehicleTurn(1, positive != 0, amount);
                const auto sec = fmt("turn flags=0x%x positive=%d amount=%08x", flags, positive, bits(amount));
                compare(sec, section(sec), {r->words()});
            }
        }
}

// ------------------------------------------------------------------ CDrivingControlHandler::onEvent
void handlerRows() {
    auto r = rig();
    // Sticks and the wheel (+8 positive, +12 amount): accelerate / brake / turn.
    for (std::int32_t id : {11, 9, 14})
        for (int positive : {0, 1})
            for (float amount : {0.75f, 0.0f}) {
                const auto c = runHandler(*r, 0x800003u, RetailAxisEvent(id, positive != 0, amount));
                require(c.thrown.empty(), "stick rows throw nothing: " + c.thrown);
                const auto sec = fmt("event %d positive=%d amount=%08x", id, positive, bits(amount));
                compare(sec, section(sec), c.rows);
            }
    // Virtual buttons: attack (Vehicle::shoot: this rig binds no K05 owner, which throws naming it), accelerate,
    // brake, next station.
    for (std::int32_t button : {0, 4, 5, 9})
        for (std::int32_t action : {0, 1, 2}) {
            const auto c = runHandler(*r, 0x800003u, RetailVirtualButtonEvent(action, button));
            const auto sec = fmt("button %d action %d", button, action);
            const auto expected = section(sec);
            if (button == 0 && action != 2) {
                require(c.thrown.find("Vehicle::shoot 0x310909") != std::string::npos,
                        "Vehicle::shoot throws naming it (got: " + c.thrown + ")");
            } else {
                require(c.thrown.empty(), sec + " throws nothing: " + c.thrown);
            }
            compare(sec, expected, c.rows);
        }
    // The radio toggle: the ToggleButton +0x40 read goes through the K11 RetailWorldHud (OG-277), which this rig
    // leaves unbound, so it throws before playRadio / stopRadio; the rows after it are setVehicleRadioOn's (driven
    // directly with the same statement order as onEvent).
    for (int toggled : {0, 1})
        for (std::uint32_t flags : {0u, 0x800000u, 0xffffffffu}) {
            const auto c = runHandler(*r, flags, RetailVirtualButtonEvent(2, RetailButtonType::radioToggle));
            require(c.thrown.find("Application +0x4c CHudManager") != std::string::npos &&
                        c.thrown.find("0x32dd5a") != std::string::npos,
                    "radioToggleToggled throws naming the unbound CHudManager (got: " + c.thrown + ")");
            Host host(r->drive);
            r->prime(flags);
            if (toggled) {
                host.playRadio(-1);
                host.setVehicleRadioOn(host.playerVehicle(), true);
            } else {
                host.stopRadio();
                host.setVehicleRadioOn(host.playerVehicle(), false);
            }
            host.log.push_back(r->words());
            const auto sec = fmt("radioToggle toggled=%d flags=0x%x", toggled, flags);
            compare(sec, section(sec), host.log);
            r->drive.stopRadio();
        }
    // The exit press: +510 is clear on a fresh Vehicle (the blocked rows need Vehicle::Update's airborne
    // store); the left door read is the original's next statement, and a Vehicle without doors throws there.
    for (int left : {0, 1})
        for (int right : {0, 1}) {
            const auto c = runHandler(*r, 0x800000u, RetailVirtualButtonEvent(2, RetailButtonType::car));
            require(c.thrown.find("+316 leftDoor vt+0xb8") != std::string::npos,
                    "the door-less Vehicle throws at the left door (got: " + c.thrown + ")");
            const auto expected = section(fmt("car blocked=0 left=%d right=%d", left, right));
            require(!expected.empty() && expected[0] == "canGoToPoint left" && c.rows.size() == 2 &&
                        c.rows[0] == "canGoToPoint left",
                    "the exit press reads +510 and asks the left door first");
            compare("car (words)", {expected.back()}, {c.rows.back()});
        }
    for (int left : {0, 1})
        for (int right : {0, 1})
            require(section(fmt("car blocked=1 left=%d right=%d", left, right)).size() == 1,
                    "a blocked exit (+510 set) calls nothing");
    // Keyboard (+984 / +988 / +992 stores).
    for (std::int32_t key : {37, 65, 38, 87, 39, 68, 40, 83})
        for (int pressed : {0, 1}) {
            const auto c = runHandler(*r, 0x800000u,
                                      RetailKeyboardEvent(static_cast<std::uint32_t>(key), key, pressed != 0));
            require(c.thrown.empty(), "keyboard rows throw nothing: " + c.thrown);
            const auto sec = fmt("key %d pressed=%d", key, pressed);
            compare(sec, section(sec), c.rows);
        }
}

// ------------------------------------------------------------------ OG-527: the car button (button 2)
// CDrivingControlHandler::onEvent 0x32dce0..0x32dd2e / 0x32e15e..0x32e2f2 through the native handler and the
// production K26 rows: +510 (retailDrivingExitBlocked, set natively through the OG-336 init-word preset), then the
// left / right door answers of the oracle, and the rows compared with the original's for every combination. The
// oracle's no-door tail ("stopDriving 7 1", then its cut) is the one K25 row exitVehicleToSidewalk.
std::vector<std::string> portCarRows(std::vector<std::string> original) {
    for (std::size_t i = 0; i + 1 < original.size(); ++i)
        if (original[i] == "stopDriving 7 1" && original[i + 1] == "cut") {
            original.erase(original.begin() + static_cast<std::ptrdiff_t>(i), original.begin() + static_cast<std::ptrdiff_t>(i) + 2);
            original.insert(original.begin() + static_cast<std::ptrdiff_t>(i), "exitVehicleToSidewalk");
            break;
        }
    return original;
}
void presetExitByte(Rig &r, std::uint8_t value) { r.car->presetInitWordsForTest(false, {false, false, false, false}, value, false, 0.0f); }
void carButtonRows() {
    for (std::uint8_t blocked : {std::uint8_t(0), std::uint8_t(1), std::uint8_t(0x80), std::uint8_t(0xff)})
        for (int left : {0, 1})
            for (int right : {0, 1}) {
                auto r = rig();
                presetExitByte(*r, blocked);
                require(retailDrivingExitBlocked(*r->car) == (blocked != 0), "Vehicle +510 is a byte test");
                const auto c = runHandler(*r, 0x800000u, RetailVirtualButtonEvent(2, RetailButtonType::car),
                                          std::array<bool, 2>{left != 0, right != 0});
                require(c.thrown.empty(), "the car button throws nothing: " + c.thrown);
                const auto sec = fmt("car blocked=%d left=%d right=%d", blocked != 0 ? 1 : 0, left, right);
                compare(sec + fmt(" (+510 0x%02x)", blocked), portCarRows(section(sec)), c.rows);
            }
    // Only the Released action reaches the branch (0x32dce2 `cmp r3, #2`): Pressed / Held / Canceled call nothing.
    for (std::int32_t action : {0, 1, 3}) {
        auto r = rig();
        const auto c = runHandler(*r, 0x800000u, RetailVirtualButtonEvent(action, RetailButtonType::car),
                                  std::array<bool, 2>{true, true});
        require(c.thrown.empty() && c.rows.size() == 1, fmt("car button action %d calls nothing", action));
    }
    // The free rows over a door-less Vehicle: the NULL door throws naming the original address.
    auto r = rig();
    rejects([&] { retailDrivingDoorCanExit(*r->car, true); }, "0x32dcf6: Vehicle +316 leftDoor", "free left door");
    rejects([&] { retailDrivingDoorCanExit(*r->car, false); }, "0x32e15e: Vehicle +320 rightDoor", "free right door");
}

// OG-604: door selection. An unpooled Vehicle's +316 / +320 are Vehicle::Load's getSceneNodeFromUID of
// "dummy_door_front_left-node" (0x3101de, stored at 0x3101e8) and "dummy_door_front_right-node" (0x3101ee, at 0x3101f8)
// on its LevelObject scene. Over a scene holding one door only, the row of that side reaches the door's position (and
// then canGoToPoint, which this door-less-physics rig's Vehicle refuses: no PhysicAttributes) while the other side reads
// the NULL door: a left / right swap in retailDrivingDoorNode or in retailDrivingDoorCanExit fails here.
std::shared_ptr<RetailActorScene> doorScene(bool left, bool right) {
    auto source = std::make_shared<RetailActorSceneSource>();
    auto node = [](const std::string &name, std::int32_t parent, const std::array<float, 3> &t) {
        CityNode n{};
        n.name = name;
        n.parent = parent;
        n.translation = t;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        return n;
    };
    source->model.path = "./door_selection.bdae";
    source->model.nodes.push_back(node("car_body-node", -1, {0, 0, 0}));
    if (left) source->model.nodes.push_back(node("dummy_door_front_left-node", 0, {-95, 40, 60}));
    if (right) source->model.nodes.push_back(node("dummy_door_front_right-node", 0, {95, 40, 60}));
    source->model.visualScenes.push_back({"visual", "visual", 0, source->model.nodes.size()});
    return std::make_shared<RetailActorScene>(std::shared_ptr<const RetailActorSceneSource>(source));
}
// The scene store (LevelObject +16) is the derived classes' (PlayerTest::switchContext's storeSceneNode); this Vehicle
// takes Vehicle::Load's place for the test: the scene, then (OG-610) Load's door statements (RetailVehicle::
// loadDoorNodes, 0x3101de..0x3101f8) unless `load` is false. Leaked as the rig's car (its destructor reaches the strict
// K08 host).
struct SceneVehicle final : RetailVehicle {
    using RetailVehicle::RetailVehicle;
    using RetailLevelObject::storeSceneNode;
};
RetailVehicle &sceneVehicle(Rig &r, bool left, bool right, bool load = true) {
    auto *v = new SceneVehicle(r.level, *r.world, r.vehicleHost);
    v->storeSceneNode(doorScene(left, right));
    if (load) v->loadDoorNodes(*v->sceneNode());
    r.car = v;
    r.seats.target = v;
    return *v;
}
void doorSelection() {
    const char *noPhysics = "Vehicle physics requires its PhysicAttributes";
    // OG-610: the +316 / +320 words are the one source. A scene that holds both dummies but whose Load never stored
    // them leaves both words NULL: the row does not look the dummy up by its uid.
    {
        auto r = rig();
        sceneVehicle(*r, true, true, false);
        require(!retailDrivingDoorNode(*r->car, true) && !retailDrivingDoorNode(*r->car, false),
                "OG-610: the door words are Load's stores only (no uid lookup of the scene)");
        rejects([&] { retailDrivingDoorCanExit(*r->car, true); }, "0x32dcf6: Vehicle +316 leftDoor",
                "OG-610: an unstored left word throws");
    }
    for (const bool left : {true, false}) {
        auto r = rig();
        sceneVehicle(*r, left, !left);
        const auto *door = retailDrivingDoorNode(*r->car, left);
        require(door && door->uid() == (left ? "dummy_door_front_left-node" : "dummy_door_front_right-node") &&
                    door->absolute()[12] == (left ? -95.0f : 95.0f) && door->absolute()[13] == 40.0f &&
                    door->absolute()[14] == 60.0f,
                fmt("the %s door is Vehicle::Load's %s dummy at its absolute position", left ? "left" : "right",
                    left ? "left" : "right"));
        require(!retailDrivingDoorNode(*r->car, !left), "the scene's missing door is NULL");
        rejects([&] { retailDrivingDoorCanExit(*r->car, left); }, noPhysics,
                fmt("the %s row reads its own door, then canGoToPoint", left ? "left" : "right"));
        rejects([&] { retailDrivingDoorCanExit(*r->car, !left); },
                left ? "0x32e15e: Vehicle +320 rightDoor" : "0x32dcf6: Vehicle +316 leftDoor",
                fmt("the %s row reads the missing door", left ? "right" : "left"));
        // The vehicleCanExit row on the resolved identity runs the same selection.
        rejects([&] { r->drive.vehicleCanExit(1, left); }, noPhysics, "vehicleCanExit selects the same door");
        rejects([&] { r->drive.vehicleCanExit(1, !left); },
                left ? "0x32e15e: Vehicle +320 rightDoor" : "0x32dcf6: Vehicle +316 leftDoor",
                "vehicleCanExit's other door is NULL");
    }
    auto r = rig();
    sceneVehicle(*r, true, true);
    require(retailDrivingDoorNode(*r->car, true)->absolute()[12] == -95.0f &&
                retailDrivingDoorNode(*r->car, false)->absolute()[12] == 95.0f,
            "both doors: left is -95 cm, right +95 cm");
}

// OG-610: CityRender's Vehicle::Load stand-in (CityVehiclePhysics::loadScene) stores +316 / +320 at Load's position
// (RetailVehicle::loadDoorNodes, 0x3101de / 0x3101ee), so the CityRender car's door row and its seat frame
// (Character::positionInVehicle's +316 / +320) read the scene's dummies through the words, and a missing dummy is a
// NULL word. A car over a synthetic flat heightmap and a synthetic Structs::Car record (the OG-197 BMW words).
void cityLoadDoorWords() {
    static const std::int32_t bmwWords[39] = {0, 20000, 12343, 0, 5000, 4000, 4, 290, 6000, 0, 98304, 0, 98304,
                                              0, 500, 0, 460, 0, 250, 1400, 820, 500, 150, 600, 4000, 0,
                                              2, 524288, 327680, 1310720, 2621440, 32768, 81920, 65536, 26214, 45,
                                              32, 24, 203};
    for (const auto [left, right] : {std::array<bool, 2>{true, true}, std::array<bool, 2>{true, false},
                                     std::array<bool, 2>{false, true}, std::array<bool, 2>{false, false}}) {
        const float half = 150000;
        CityMesh mesh;
        mesh.name = "heightmap";
        mesh.positions = {{-half, -half, 0}, {half, -half, 0}, {half, half, 0}, {-half, half, 0}};
        mesh.buffers = {{"", {0, 1, 2, 0, 2, 3}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}};
        CityNavigation navigation;
        navigation.buffers.resize(8);
        auto &buffer = navigation.buffers[0];
        buffer.roadFlags.assign(2, 0);
        for (std::size_t i = 0; i < buffer.neighbors.size(); ++i) buffer.neighbors[i].assign(2, i < 6 ? UINT16_MAX : 0);
        buffer.overlaps.resize(2);
        navigation.materialBuffers = {0, 2, 3, 4, 5, 1, 6, 7};
        navigation.cliffVertexKeys.resize(mesh.positions.size() * 2);
        RetailPhysicAttributesWorld world;
        CityVehicleWorld contacts;
        world.initWorld(contacts.listener(), contacts.filter());
        RetailHeightTerrain terrain(mesh, navigation);

        CityActor actor{};
        actor.name = "BMW";
        // The OG-108 car fixture's shape (retail_vehicle test carSource): car_body-node, the skinned mesh CreateBody
        // sizes the hull from, the four wheels; then the door dummies of this case under car_body-node.
        auto &m = actor.model;
        m.path = "./og610_car.bdae";
        m.materialCatalog = {{"material", CityMaterial{}}};
        CityMesh skinMesh;
        skinMesh.name = "car_body-mesh-morpher-skin";
        skinMesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        skinMesh.buffers.push_back({"symbol", {0, 1, 2}});
        skinMesh.rawBoundsCm = std::array<std::array<float, 3>, 2>{{{-90, -220, 0}, {90, 220, 140}}};
        m.meshes.push_back(skinMesh);
        auto node = [](const std::string &name, const std::array<float, 3> &t) {
            CityNode n{};
            n.name = name;
            n.parent = 0;
            n.translation = t;
            n.rotation = {0, 0, 0, 1};
            n.scale = {1, 1, 1};
            return n;
        };
        CityNode body = node("car_body-node", {0, 0, 0});
        body.parent = -1;
        m.nodes.push_back(body);
        CityNode skin = node("car_body-mesh-morpher-skin-holder", {0, 0, 0});
        skin.geometry.push_back({"", "car_body-mesh-morpher-skin", {{"", "", 0}}});
        skin.instances.push_back({3, 0, "", "car_body-mesh-morpher-skin", false});
        m.nodes.push_back(skin);
        m.nodes.push_back(node("wheel_front_left-node", {-80, -150, 30}));
        m.nodes.push_back(node("wheel_front_right-node", {80, -150, 30}));
        m.nodes.push_back(node("wheel_back_left-node", {-80, 150, 30}));
        m.nodes.push_back(node("wheel_back_right-node", {80, 150, 30}));
        if (left) m.nodes.push_back(node("dummy_door_front_left-node", {-95, 40, 60}));
        if (right) m.nodes.push_back(node("dummy_door_front_right-node", {95, 40, 60}));
        m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
        actor.vehicleMetatype = 0;
        CityVehicleDefinition d{};
        d.name = "BMW";
        d.model = actor.model.path;
        d.objectFields = {3, 0, 400, 46};
        d.poolSize = 1;
        d.scale = {1, 1, 1};
        std::copy(std::begin(bmwWords), std::end(bmwWords), d.vehicleWords.begin());
        for (std::uint32_t offset : {84u, 108u, 116u, 132u, 172u})
            d.textFields[offset] = "";
        actor.vehicleRecord = d;
        CityVehiclePhysics car(actor, d, terrain, navigation, world.world(), contacts, {0, 0, 0}, 0, std::nullopt,
                               100);
        auto &v = car.vehicle();
        auto &root = v.sceneNode()->root();
        const std::string label = fmt("OG-610 CityRender Load left=%d right=%d: ", left ? 1 : 0, right ? 1 : 0);
        for (const bool side : {true, false}) {
            const bool present = side ? left : right;
            const auto *word = retailDrivingDoorNode(v, side);
            require(word == root.findUid(retailVehicleDoorNodeUid(side)) && (word != nullptr) == present,
                    label + (side ? "+316" : "+320") + " is the scene's " + (side ? "left" : "right") +
                        " door dummy (NULL when missing)");
            if (present) {
                require(car.seatFrame(side).door == word->absolute(),
                        label + "the seat frame reads the stored door word");
            } else {
                const auto needle = std::string("OG-537: the Vehicle's door dummy +") + (side ? "316" : "320") + " is NULL";
                rejects([&] { car.seatFrame(side); }, needle.c_str(), label + "a missing door word throws in the seat frame");
            }
        }
    }
}

// ------------------------------------------------------------------ CControlManager::enterCar radio statements
void enterCarRows() {
    for (std::uint32_t flags : {0u, 0x800000u, 0xffffffffu, 0xff7fffffu})
        for (std::uint32_t radio : {0u, 1u, 0xfffffffeu}) {
            auto r = rig();
            r->prime(flags);
            const bool on = r->drive.vehicleRadioOn(1);
            const auto sec = fmt("enterCar flags=0x%x radio=0x%x", flags, radio);
            compare(sec, section(sec), {fmt("= toggled %d radio 0x%x", on ? 1 : 0, retailHudRadioFlags(on, radio))});
            rejects([&] { r->drive.setRadioToggle(on); }, "CControlManager::enterCar 0x32d3ca: Application +0x4c CHudManager",
                    "setRadioToggle throws naming the unbound CHudManager");
            require(r->car->driveFlags() == flags, "the throw leaves the Vehicle untouched");
        }
}

// ------------------------------------------------------------------ SoundManager radio
void radioRows() {
    auto r = rig();
    Sound reference;
    const auto step = [&](const char *what, auto part, auto direct) {
        part();
        direct();
        require(r->sound.state() == reference.state(), std::string(what) + ": SoundManager words " + r->sound.state() +
                                                            " vs " + reference.state());
        require(r->sound.media->rows == reference.media->rows, std::string(what) + ": media calls");
    };
    step("playRadio -1", [&] { r->drive.playRadio(-1); }, [&] { reference.audio.playRadio(-1); });
    require(r->sound.audio.radioOn(), "playRadio sets flag 1");
    step("nextRadioStation", [&] { r->drive.nextRadioStation(); }, [&] { reference.audio.nextRadioStation(); });
    require(r->sound.audio.radioStationIndex() == 1, "nextRadioStation moves to station 1");
    step("playRadio 3", [&] { r->drive.playRadio(3); }, [&] { reference.audio.playRadio(3); });
    step("stopRadio", [&] { r->drive.stopRadio(); }, [&] { reference.audio.stopRadio(); });
    require(!r->sound.audio.radioOn(), "stopRadio clears flag 1");
    require(!r->sound.media->rows.empty(), "the radio reached the media backend");
}

// ------------------------------------------------------------------ the remaining rows and boundaries
void boundaries() {
    auto r = rig();
    // setVehicleControl: index 0 / 1 / 2 are +984 / +988 / +992.
    r->prime(0);
    r->drive.setVehicleControl(1, 1, 2.5f);
    require(r->car->state().scriptedControls[0] == 0.125f && r->car->state().scriptedControls[1] == 2.5f &&
                r->car->state().scriptedControls[2] == 7.0f,
            "setVehicleControl(1) stores +988 only");
    rejects([&] { r->drive.setVehicleControl(1, 3, 0.0f); }, "+984 + 4 * 3", "index 3 has no original store");
    rejects([&] { r->drive.setVehicleControl(1, -1, 0.0f); }, "+984 + 4 * -1", "index -1 has no original store");
    // vehicleRadioOn / setVehicleRadioOn: bit 23 only.
    r->prime(0x12345678u);
    r->drive.setVehicleRadioOn(1, true);
    require(r->car->driveFlags() == (0x12345678u | 0x800000u) && r->drive.vehicleRadioOn(1), "radio on sets bit 23");
    r->drive.setVehicleRadioOn(1, false);
    require(r->car->driveFlags() == (0x12345678u & ~0x800000u) && !r->drive.vehicleRadioOn(1), "radio off clears bit 23");
    // vehicleExitBlocked: Vehicle +510 (clear on a fresh Vehicle).
    require(!r->drive.vehicleExitBlocked(1), "a fresh Vehicle's +510 is clear");
    // vehicleCanExit: NULL doors (the original calls vt+0xb8 on them unconditionally).
    rejects([&] { r->drive.vehicleCanExit(1, true); }, "+316 leftDoor vt+0xb8", "NULL left door");
    rejects([&] { r->drive.vehicleCanExit(1, false); }, "+320 rightDoor vt+0xb8", "NULL right door");
    // vehicleShoot (OG-276): the Vehicle is resolved first, then Vehicle::shoot 0x310909's K05 owner
    // (RetailWorldPlayerAttack::vehicleShoot, replayed against the original in world_host_player_attack_test).
    rejects([&] { r->drive.vehicleShoot(1); }, "Vehicle::shoot 0x310909: its owner", "Vehicle::shoot unbound");
    rejects([&] { r->drive.vehicleShoot(0); }, "NULL Vehicle", "Vehicle::shoot of the NULL vehicle");
    {
        std::vector<RetailVehicle *> shot;
        auto owners = r->owners();
        owners.vehicleShoot = [&](RetailVehicle &v) { shot.push_back(&v); };
        RetailWorldControlsDrive bound{owners};
        bound.vehicleShoot(1);
        require(shot == std::vector<RetailVehicle *>{r->car}, "Vehicle::shoot runs on the resolved Vehicle");
        rejects([&] { bound.vehicleShoot(0); }, "NULL Vehicle", "bound Vehicle::shoot of the NULL vehicle");
        require(shot.size() == 1, "the NULL Vehicle never reaches the owner");
    }
    // radio toggle rows.
    rejects([&] { r->drive.radioToggleToggled(); }, "0x32dd5a: Application +0x4c CHudManager", "radioToggleToggled");
    rejects([&] { r->drive.setRadioToggle(true); }, "0x32d3ca: Application +0x4c CHudManager", "setRadioToggle");
    // Identities: NULL, unknown, a word with no Vehicle object, no Player host.
    rejects([&] { r->drive.vehicleAccelerate(0, 1.0f); }, "NULL Vehicle", "identity 0");
    rejects([&] { r->drive.vehicleBrake(3, 1.0f); }, "control object 3", "identity 3");
    const auto gone = "object word " + std::to_string(testWord("gone").id()) + " holds no Vehicle object";
    rejects([&] { r->drive.vehicleTurn(2, true, 1.0f); }, gone.c_str(), "a word without a Vehicle");
    r->hostBound = false;
    rejects([&] { r->drive.vehicleRadioOn(1); }, "RetailPlayerObjectHost::vehicleObject", "no K04 host");
    r->hostBound = true;
    // The resolution reaches the K20 seat of the K04 object.
    require(&r->drive.vehicle(1, "test") == r->car, "identity 1 is the seat's RetailVehicle");
    // Vehicle::accelerate's float word is stored as given (the oracle's -0.5 row).
    r->drive.vehicleAccelerate(1, fromBits(0xbf000000u));
    require(r->car->state().accelerationAmount == -0.5f, "accelerate stores the amount");
}
} // namespace

int main() {
    try {
        setterRows();
        handlerRows();
        carButtonRows();
        doorSelection();
        cityLoadDoorWords();
        enterCarRows();
        radioRows();
        boundaries();
        std::cout << "world_host_controls_drive: " << checks << " checks passed ("
                  << sizeof oracle / sizeof oracle[0] << " original rows)\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
