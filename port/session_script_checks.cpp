#include "session_script_checks.h"

#include "StateMachine.h"
#include "filesystem.h"
#include "menu_runtime.h"
#include "retail_application.h"
#include "retail_audio.h"
#include "retail_device_screen.h"
#include "retail_player_object.h"
#include "retail_save.h"
#include "retail_visibility.h"
#include "win32_touch.h"
#include "world_session.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
constexpr int kindGameplay = 1, kindBusted = 3, kindFailure = 7;
constexpr int32_t categoryVehicle = 3, categoryNpc = 5, categoryShop = 13;
constexpr int32_t metatypeDriveCheckpoint = 23, metatypeWalkCheckpoint = 34;
constexpr uint32_t npcTagged = 0x100000u, vehicleTagged = 1u << 25;
// A tap within about 3 seconds of a scene's Dialog can stop the scripts 47 and 52, in the original too (AI.md).
constexpr int32_t dialogTapAfter = 110;
constexpr int32_t standsAfter = 3600; // two minutes on one command

using State = RetailScriptVm::State;

// The commands that wait for the player.
bool waitsForPlayer(int32_t opcode)
{
    static const std::set<int32_t> codes{64, 86, 87, 88, 89, 90, 91, 101, 104, 105, 108, 116};
    return codes.count(opcode) != 0;
}

struct Interrupted {}; // a failure screen, or the script's end, in the middle of a stage

class ScriptCheck {
public:
    ScriptCheck(const SessionInputSmoke& game, const SessionScriptCheckRequest& request,
                const std::function<void(bool)>& draws, const std::function<uint64_t()>& frameDigest)
        : g(game), id(uint32_t(request.script)), started(request.started), variant(request.variant), draws(draws), frameDigest(frameDigest) {}

    void run()
    {
        if (id < vm().scriptCount() && !started)
            throw std::runtime_error(name() + ": Continue did not start the script.");
        if (id >= vm().scriptCount()) throw std::runtime_error("There is no script " + std::to_string(id) + '.');
        g.sound.setBusVolumes(0, 0);
        begun = true;
        over = vm().state(id) == State::locked; // a script without a wait is over within the frame that starts it
        if (over) say("the script was over before the first frame");
        else noticeStage();
        std::string outcome = "stands";
        try {
            outcome = variant.empty() ? play() : playVariant();
        } catch (const std::exception& error) {
            say("stopped by an error: " + std::string(error.what()));
            report("error");
            throw;
        }
        report(outcome);
        if (outcome != "ended") throw std::runtime_error(name() + ": the script did not end (" + outcome + ").");
    }

private:
    const SessionInputSmoke& g;
    uint32_t id;
    bool started;
    std::string variant;
    const std::function<void(bool)>& draws;
    const std::function<uint64_t()>& frameDigest;
    int32_t frames = 0, failures = 0, expectedFailures = 0, highest = -1;
    int32_t since = 0; // frames on the present command
    std::pair<int32_t, int32_t> command{-1, -1};
    bool begun = false, over = false, failing = false, keepWell = true;
    int32_t lastTap = 0;
    size_t photoSide = 0;
    std::set<const RetailNpc*> crews; // the police in cars
    int32_t crewOut = 0;              // how many of them got out
    int32_t bribes = 0;
    int32_t lastWaypoint = -1;
    std::set<int32_t> stages; // the commands of this script that waited for the player and went on
    int32_t stageAt = -1, stageSince = 0;
    std::string stageText;
    uint64_t digest = 0xcbf29ce484222325ull;

    // ---- the running world
    RetailScriptVm& vm() const { return g.session.host().scripts()->vm(); }
    RetailScriptHost& world() const { return g.session.scriptHost(); }
    RetailPlayerObject& player() const
    {
        auto* const object = g.session.player().get(); // not a share: the world owns it
        if (!object) throw std::runtime_error(name() + ": no PlayerTest.");
        return *object;
    }
    RetailGameObjectManagerLists& lists() const { return g.session.loader().manager()->lists(); }
    bool seated() const { return (player().flags240() & RetailPlayer::inVehicleFlag) != 0; }
    bool top(int kind) const
    {
        StateBase* const state = retailStateMachineTop(g.states);
        return state && state->isKindOf(kind);
    }
    bool playable() const
    {
        return top(kindGameplay) && g.hud.isVisible() && !g.hud.isLocked() &&
               !g.session.host().controlManager().isLocked() && !g.session.host().inCinematic();
    }
    std::string name() const { return "Script check " + std::to_string(id) + (variant.empty() ? "" : ":" + variant); }
    void say(const std::string& what) const
    {
        std::cout << name() << ": frame " << frames << ", " << what << ".\n" << std::flush;
    }
    [[noreturn]] void fail(const std::string& what) const { throw std::runtime_error(name() + ": " + what + " (" + where() + ")."); }

    static std::string words(const RetailScriptCommand& c)
    {
        std::string text = "op " + std::to_string(c.opcode);
        for (int i = 1; i < 4; ++i)
            if (!c.text(i).empty()) text += ' ' + c.text(i);
            else if (c.number(i)) text += ' ' + std::to_string(c.number(i));
        return text;
    }
    std::string where() const
    {
        std::ostringstream out;
        for (uint32_t i = 0; i < vm().scriptCount(); ++i) {
            const auto state = vm().state(i);
            if (state == State::locked) continue;
            const auto* c = vm().peekCommand(i, 0);
            out << i << '@' << vm().commandIndex(i) << (state == State::running ? "" : state == State::frozen ? " frozen" : " waits for its child");
            if (c && state == State::running) out << " (" << words(*c) << ')';
            out << ", ";
        }
        out << "mission state " << g.session.host().mission()->getState() << ", cinematic " << g.session.host().cinematicState()
            << ", wanted " << world().wantedLevel() << ", " << (seated() ? "seated" : "on foot") << ", car state "
            << player().carState().carState << ", health " << player().getHealth() << ", clip " << player().currentAnimationId()
            << (g.hud.isVisible() ? "" : ", no HUD") << (g.hud.isLocked() || g.session.host().controlManager().isLocked() ? ", locked" : "");
        if (const auto at = current())
            if (const auto* c = vm().peekCommand(*at, 0); c)
                for (int i = 1; i < 3; ++i)
                    if (auto* const named = c->text(i).empty() ? nullptr : object(c->text(i))) {
                        out << ", " << c->text(i) << (named->enabled() ? "" : " (not enabled)");
                        if (hasPosition(*named)) {
                            const auto p = named->getPosition();
                            out << ' ' << int(distance(*named)) << " away at " << int(p[0]) << ' ' << int(p[1]) << ' ' << int(p[2]);
                        }
                        if (auto* const car = dynamic_cast<RetailVehicle*>(named)) {
                            out << ", health " << car->getHealth() << ", " << int(car->getSpeed()) << " km/h";
                            if (const auto path = world().vehiclePath(handle(car)))
                                out << ", waypoint " << world().vehicleWaypoint(handle(car)) << " of " << world().pathSize(path);
                        }
                    }
        if (!top(kindGameplay)) out << ", another state on top";
        if (g.menu.menuHost().depth() > 0) out << ", menu " << g.menu.menuHost().currentStateName();
        if (player().sceneNode()) {
            const auto p = player().getPosition();
            out << ", at " << int(p[0]) << ' ' << int(p[1]) << ' ' << int(p[2]);
        }
        return out.str();
    }

    // A LevelObject's position is its scene node's; a Checkpoint's is its own.
    static bool hasPosition(RetailLevelObject& object)
    {
        return object.sceneNode() || dynamic_cast<RetailTransformation*>(&object);
    }

    // ---- one frame
    void hash(const void* data, size_t size)
    {
        for (size_t i = 0; i < size; ++i) digest = (digest ^ static_cast<const uint8_t*>(data)[i]) * 0x100000001b3ull;
    }
    template <class T> void hash(const T& value) { hash(&value, sizeof value); }

    // The script itself, or the child it waits for.
    std::optional<uint32_t> current() const
    {
        uint32_t at = id;
        for (int depth = 0; depth < 6 && vm().state(at) == State::waitingForChild; ++depth) {
            bool found = false;
            for (uint32_t i = 0; i < vm().scriptCount() && !found; ++i)
                if (i != at && vm().parent(i) == at && (vm().state(i) == State::running || vm().state(i) == State::waitingForChild)) {
                    at = i;
                    found = true;
                }
            if (!found) return std::nullopt;
        }
        return vm().state(at) == State::running ? std::optional<uint32_t>(at) : std::nullopt;
    }

    void frame()
    {
        ++frames;
        const bool draw = frames % 8 == 0;
        draws(draw);
        try {
            g.step();
        } catch (const std::exception& error) {
            throw std::runtime_error("the game's frame threw: " + std::string(error.what()));
        }
        observe();
        if (draw) hash(frameDigest());
    }

    void noticeStage()
    {
        const auto* c = vm().state(id) == State::running ? vm().peekCommand(id, 0) : nullptr;
        if (!c || !waitsForPlayer(c->opcode) || stageAt == vm().commandIndex(id)) return;
        stageAt = vm().commandIndex(id);
        stageSince = frames;
        stageText = words(*c);
    }
    void observe()
    {
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                auto* const object = dynamic_cast<RetailLevelObject*>(entry);
                if (!object || !object->enabled() || !object->sceneNode()) continue;
                if (auto* const npc = dynamic_cast<RetailNpc*>(object)) {
                    const bool rides = npc->getVehicle() != nullptr;
                    if (npc->isCop() && !npc->isDead())
                        if (rides) crews.insert(npc);
                        else if (crews.erase(npc)) ++crewOut;
                    // One who sits in a car that has no scene node any more has no position either.
                    if (rides && !g.session.npcVehicles().vehicle(*npc->getVehicle()).sceneNode()) continue;
                }
                hash(object->getPosition());
            }
        hash(player().getHealth());
        const auto state = vm().state(id);
        const auto index = vm().commandIndex(id);
        hash(index);
        if (state != State::locked) begun = true;
        // finalize 0x339c81 rewinds an ended script and locks it.
        else if (begun) over = true;
        if (begun && !over && index > highest) highest = index;
        if (stageAt >= 0 && index != stageAt) {
            if (index > stageAt || over) {
                if (stages.insert(stageAt).second)
                    say("command " + std::to_string(stageAt) + " (" + stageText + ") went on after " + std::to_string(frames - stageSince) + " frames");
            }
            stageAt = -1;
        }
        if (!over) noticeStage();
        std::pair<int32_t, int32_t> now{-1, -1};
        if (const auto at = current()) now = {int32_t(*at), vm().commandIndex(*at)};
        int32_t waypoint = -1; // WaitPathEnded (49): on the way as long as the waypoints go by
        if (now.first >= 0)
            if (const auto* c = vm().peekCommand(uint32_t(now.first), 0); c && c->opcode == 49)
                if (auto* const car = dynamic_cast<RetailVehicle*>(object(c->text(1)))) waypoint = world().vehicleWaypoint(handle(car));
        since = now == command && waypoint == lastWaypoint ? since + 1 : 0;
        lastWaypoint = waypoint;
        if (since % 50 == 49) trace("still there");
        command = now;
        const bool failed = g.session.failureState() != nullptr;
        if (failed && !failing) {
            ++failures;
            say("the failure screen came: " + where());
        }
        failing = failed;
        if (keepWell && !failed && player().sceneNode()) {
            player().damageDisabled = true; // PlayerTest +382, the original's own cheat
            if (frames % 10 == 0) keepMissionObjects();
        }
    }
    void wait(int count)
    {
        for (int i = 0; i < count; ++i) frame();
    }

    // ---- what the script names
    RetailLevelObject* object(const std::string& text) const
    {
        if (text == "Player") return &player();
        if (text == "Me") return reinterpret_cast<RetailLevelObject*>(vm().manager().me);
        return reinterpret_cast<RetailLevelObject*>(world().gameObjectByName(text, false));
    }
    static RetailScriptObject handle(RetailLevelObject* value) { return reinterpret_cast<RetailScriptObject>(value); }
    RetailLevelObject& need(const std::string& text) const
    {
        auto* const found = object(text);
        if (!found) fail("the script names " + text + ", which does not exist");
        return *found;
    }
    RetailVehicle& needCar(const std::string& text) const
    {
        auto* const car = dynamic_cast<RetailVehicle*>(&need(text));
        if (!car) fail(text + " is no Vehicle");
        return *car;
    }
    std::vector<const RetailScriptCommand*> commands() const
    {
        std::vector<const RetailScriptCommand*> all;
        for (int32_t i = 0; i < vm().commandCount(id); ++i) all.push_back(vm().peekCommand(id, i - vm().commandIndex(id)));
        return all;
    }
    // ProtectNPC (69), ProtectCar (70) and the bomb's car (74) fail the mission when their object dies in the traffic.
    void keepMissionObjects()
    {
        for (const auto* c : commands()) {
            if (c->opcode != 69 && c->opcode != 70 && c->opcode != 74) continue;
            const auto& text = c->opcode == 70 ? c->text(1) : c->text(2);
            auto* const kept = object(text);
            if (!kept || !kept->enabled()) continue;
            if (auto* const car = dynamic_cast<RetailVehicle*>(kept)) {
                if (!car->isDead()) car->setHealth(car->getMaxHealth());
            } else if (auto* const character = dynamic_cast<RetailCharacter*>(kept)) {
                if (!character->isDead()) character->setHealth(character->getMaxHealth());
            }
        }
    }

    // ---- the player's hands
    void touch(float x, float y, UINT message)
    {
        RECT client{};
        if (!GetClientRect(g.window, &client) || client.right <= 0 || client.bottom <= 0) fail("the window has no client area");
        const POINT at = g.touch.clientPoint(x, y, client);
        g.touch.message(g.window, message, message == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM(int(at.x), int(at.y)));
    }
    void tap(float x, float y)
    {
        touch(x, y, WM_LBUTTONDOWN);
        wait(3);
        touch(x, y, WM_LBUTTONUP);
        wait(1);
        lastTap = frames;
    }
    bool tapWidget(const char* button)
    {
        const auto centre = g.menu.centreOf(button);
        if (!centre) return false;
        tap(float(centre->first), float(centre->second));
        return true;
    }
    bool press(std::initializer_list<uint16_t> slots, int held = 3)
    {
        for (const auto slot : slots) {
            if (!g.hud.componentVisible(slot)) continue;
            const auto at = g.hud.component(slot)->touchRegion;
            touch((at[0] + at[2]) / 2, (at[1] + at[3]) / 2, WM_LBUTTONDOWN);
            wait(held);
            touch((at[0] + at[2]) / 2, (at[1] + at[3]) / 2, WM_LBUTTONUP);
            wait(1);
            return true;
        }
        return false;
    }
    void key(WPARAM code)
    {
        g.touch.message(g.window, WM_KEYDOWN, code, 0);
        wait(3);
        g.touch.message(g.window, WM_KEYUP, code, 0);
        wait(3);
    }

    bool answerable() const { return g.session.failureState() || g.menu.menuHost().depth() > 0; }
    // Whatever stands between the player and the game: a dialog, a caption, a shop, the failure screen. True: it used frames.
    bool answer()
    {
        if (g.session.failureState()) {
            wait(100);
            if (g.session.failureState()) tap(240, 160);
            wait(20);
            return true;
        }
        if (g.menu.menuHost().depth() > 0) {
            const std::string page = g.menu.menuHost().currentStateName();
            wait(20);
            if (g.menu.menuHost().depth() == 0) return true;
            if (page == "CopBribe") {
                ++bribes;
                if (!tapWidget(variant == "arrest-refused" ? "btnNo" : "btnYes")) fail("the bribe shows no answer");
                wait(30);
                return true;
            }
            if ((page == "BlockingTutorial" && tapWidget("btnOk")) || tapWidget("btnClose")) wait(20);
            else key(VK_ESCAPE);
            return true;
        }
        for (uint32_t i = 0; i < vm().scriptCount(); ++i) {
            if (vm().state(i) != State::running) continue;
            const auto* c = vm().peekCommand(i, 0);
            if (c && c->opcode == 56 && frames - lastTap > dialogTapAfter && since > dialogTapAfter) {
                tap(240, 160);
                return true;
            }
        }
        return false;
    }

    // ---- the stages
    float distance(const RetailLevelObject& to) const
    {
        const auto a = player().getPosition(), b = const_cast<RetailLevelObject&>(to).getPosition();
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    }
    RetailVehicle* ownCar() const
    {
        const auto vehicle = seated() ? player().getVehicle() : nullptr;
        return vehicle ? &g.session.npcVehicles().vehicle(*vehicle) : nullptr;
    }
    // Any car the player can take: a parked one, or with `moving` one of the traffic (whose driver appears when he is thrown out).
    RetailVehicle* nearestCar(bool moving, const std::set<const RetailVehicle*>& except) const
    {
        RetailVehicle* best = nullptr;
        float nearest = 0;
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                auto* const car = dynamic_cast<RetailVehicle*>(entry);
                if (!car || !car->sceneNode() || !car->body() || car->isDead() || !car->pooledScene().leftDoor || except.count(car) ||
                    car->driverObject() || !car->enabled() || (moving && !(car->getSpeed() > 5)))
                    continue;
                const float away = distance(*car);
                if (!best || away < nearest) best = car, nearest = away;
            }
        return best;
    }
    // To the drive checkpoints of all scripts in turn: they lie on roads, where the game's cars appear.
    void toNextRoad()
    {
        lastRoad = frames;
        std::vector<RetailLevelObject*> places;
        for (uint32_t s = 0; s < vm().scriptCount(); ++s)
            for (int32_t i = 0; i < vm().commandCount(s); ++i)
                if (const auto* c = vm().peekCommand(s, i - vm().commandIndex(s)); c && c->opcode == 105)
                    if (auto* const place = object(c->text(1)); place && std::find(places.begin(), places.end(), place) == places.end())
                        places.push_back(place);
        if (places.empty()) fail("no script has a drive checkpoint");
        moveTo(*places[roads++ % places.size()]);
    }
    size_t roads = 0;
    int32_t lastRoad = 0;
    // Up to a policeman on foot: armed ones shoot from 12 metres and only arrest a player within 2 (NPC::_detect 0x2ff181).
    void meetPoliceman()
    {
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                auto* const npc = dynamic_cast<RetailNpc*>(entry);
                if (!npc || !npc->enabled() || !npc->sceneNode() || npc->isDead() || !npc->isCop() || npc->getVehicle() || distance(*npc) > 3000)
                    continue;
                const auto at = npc->getPosition(), front = npc->getFront();
                player().setPosition({at[0] + 120 * front[0], at[1] + 120 * front[1], at[2] + 50});
                trace("met a policeman");
                return;
            }
    }
    // In front of the nearest police car, a few metres away, so that it finds the player.
    void meetPoliceCar()
    {
        RetailVehicle* best = nullptr;
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                auto* const car = dynamic_cast<RetailVehicle*>(entry);
                if (car && car->enabled() && car->sceneNode() && car->body() && !car->isDead() && car->kind240() == 3 &&
                    (!best || distance(*car) < distance(*best)))
                    best = car;
            }
        if (!best) {
            // None yet: beside the nearest traffic, where the game lets its cars appear.
            best = nearestCar(true, {});
            if (!best && frames - lastRoad > 240) toNextRoad();
            if (!best || distance(*best) < 2500) return;
        } else if (distance(*best) < 1500) return;
        const auto at = best->getPosition(), front = best->getFront(), right = best->getRight();
        player().setPosition({at[0] + 900 * front[0] + 250 * right[0], at[1] + 900 * front[1] + 250 * right[1], at[2] + 100});
        trace("met a police car");
    }
    // To the car's door, then the car button: PlayerTest::initDriving and updateCarInteraction do the rest.
    bool enter(RetailVehicle& car)
    {
        for (int tries = 0; tries < 6; ++tries) {
            if (ownCar() == &car) return true;
            if (g.session.failureState() || over) return false;
            if (seated()) leave();
            if (!car.enabled() || !car.sceneNode() || !car.pooledScene().leftDoor) return false;
            const auto door = car.pooledScene().leftDoor->absolute();
            const auto right = car.getRight();
            const float side = tries % 2 ? 110.f : 75.f;
            player().setPosition({door[12] + side * right[0], door[13] + side * right[1], door[14] + side * right[2]});
            for (int i = 0; i < 30 && !(g.hud.componentVisible(hudEnterCar) && i > 4); ++i) frame();
            if (!press({hudEnterCar})) continue;
            for (int i = 0, idle = 0; i < 900 && !(seated() && player().carState().carState == 0) && idle < 60; ++i) {
                frame();
                if (g.session.failureState()) return false;
                idle = player().carState().carState != 0 || (player().flags240() & 0x1000u) || seated() ? 0 : idle + 1;
            }
        }
        return ownCar() == &car;
    }
    bool leave()
    {
        for (int tries = 0; tries < 4 && seated(); ++tries) {
            for (int i = 0; i < 200 && player().carState().carState != 0; ++i) frame();
            press({hudButton44, hudButton88, hudButton96});
            for (int i = 0; i < 300 && (seated() || player().carState().carState != 0); ++i) frame();
        }
        return !seated();
    }
    void wanted(int32_t level)
    {
        if (world().wantedLevel() == level) return;
        world().setWantedLevel(level);
        world().processWantedLevel();
    }
    void moveTo(RetailLevelObject& target)
    {
        auto* const car = ownCar();
        world().moveObject(car ? handle(car) : world().player(), handle(&target)); // ScriptManager::moveObject 0x33f0f9
        // The world runs around the player, whose place a car gives him in its own update: far away it would have none.
        if (car) player().setPosition(car->getPosition());
    }

    void checkpoint(const RetailScriptCommand& c)
    {
        auto& target = need(c.text(1));
        const auto at = handle(&target);
        if (world().objectCategory(at) == categoryShop) return shop(target);
        const auto metatype = world().metatype(at);
        if (c.opcode == 105 && !c.text(2).empty() && object(c.text(2))) {
            if (!enter(needCar(c.text(2)))) return;
        } else if (metatype == metatypeDriveCheckpoint && !seated()) {
            static std::set<const RetailVehicle*> tried;
            if (auto* const car = nearestCar(false, tried)) {
                tried.insert(car);
                if (!enter(*car)) return;
            } else return;
        } else if (metatype == metatypeWalkCheckpoint && seated()) {
            if (!leave()) return;
        }
        if (g.session.failureState() || over) return;
        const int32_t least = world().checkpointMinimumWanted(at), most = world().checkpointMaximumWanted(at), now = world().wantedLevel();
        if (least != -1 && now < least) wanted(least);
        if (most != -1 && now > most) wanted(most);
        const auto before = command;
        moveTo(target);
        wait(10);
        if (command == before && ownCar()) {
            press({hudButton52, hudButton60, hudButton56}, 20);
            trace("drove at the checkpoint");
            wait(20);
        }
    }
    void trace(const char* what) const
    {
        if (std::getenv("OPENGANGSTAR_OG748_TRACE")) say(std::string(what) + ": " + where());
    }
    void shop(RetailLevelObject& target)
    {
        const bool repair = world().metatype(handle(&target)) != 31 && world().metatype(handle(&target)) != 33;
        if (seated() && !repair) leave();
        else if (!seated() && repair) {
            for (const auto* c : commands())
                if (c->opcode == 105 && !c->text(2).empty()) {
                    if (auto* const car = dynamic_cast<RetailVehicle*>(object(c->text(2))); car && car->enabled() && !enter(*car)) return;
                    break;
                }
        }
        moveTo(target);
        for (int i = 0; i < 60 && !g.hud.componentVisible(hudEnterShop); ++i) frame();
        press({hudEnterShop});
        wait(10);
    }

    void hurt(RetailLevelObject& target)
    {
        if (&target == ownCar()) { // from a distance, on foot: a burning car takes its driver with it
            leave();
            return;
        }
        if (!target.enabled()) {
            // A driver sits hidden in his car.
            if (auto* const npc = dynamic_cast<RetailNpc*>(&target); npc && npc->getVehicle())
                hurt(g.session.npcVehicles().vehicle(*npc->getVehicle()));
            else frame();
            return;
        }
        if (distance(target) > 2500 && !seated()) {
            const auto at = target.getPosition();
            player().setPosition({at[0] + 400, at[1], at[2] + 50});
            wait(5);
        }
        if (auto* const car = dynamic_cast<RetailVehicle*>(&target)) {
            if (!car->isDead()) car->applyDamage(car->getHealth() + 1);
        } else if (auto* const character = dynamic_cast<RetailCharacter*>(&target)) {
            if (!character->isDead()) character->applyDamage(character->getHealth() + 1, &player(), true);
        }
        wait(15);
    }
    void hurtTagged()
    {
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                if (auto* const npc = dynamic_cast<RetailNpc*>(entry); npc && (npc->flags356Word() & npcTagged) && !npc->isDead()) return hurt(*npc);
                if (auto* const car = dynamic_cast<RetailVehicle*>(entry); car && (car->vehicleFlags() & vehicleTagged) && !car->isDead()) return hurt(*car);
            }
        wait(15);
    }

    // SpyTarget (100) and StayWithin (71) last until MissionClearConditions (68).
    const RetailScriptCommand* keptDistance() const
    {
        for (int32_t i = -1; vm().commandIndex(id) + i >= 0; --i) {
            const auto* c = vm().peekCommand(id, i);
            if (!c || c->opcode == 68) return nullptr;
            if (c->opcode == 100 || c->opcode == 71) return c;
        }
        return nullptr;
    }
    // Behind the object the player has to follow. True: it used frames.
    bool follow()
    {
        const auto* c = vm().state(id) == State::running ? keptDistance() : nullptr;
        auto* const target = c ? object(c->text(1)) : nullptr;
        if (!target || !target->enabled() || !target->sceneNode() || target == ownCar()) return false;
        const float most = float(c->number(2)), least = c->opcode == 100 ? float(c->number(3)) : 0;
        const float away = distance(*target), room = (most - least) / 4;
        if (away > least + room && away < most - room) return false;
        const auto at = target->getPosition();
        const auto front = target->getFront();
        const float behind = c->opcode == 100 ? (most + least) / 2 : std::min(most / 3, 4000.f);
        const std::array<float, 3> place{at[0] - behind * front[0], at[1] - behind * front[1], at[2] + 60};
        if (auto* const car = ownCar()) car->setPosition(place);
        player().setPosition(place);
        trace("followed");
        wait(4);
        return true;
    }

    using Danger = std::vector<std::pair<std::array<float, 3>, float>>; // a place and how far to stay away from it
    // The nearest drive checkpoint of any script that is far enough from all of them.
    RetailLevelObject* placeFarFrom(const Danger& from) const
    {
        RetailLevelObject* best = nullptr;
        float nearest = 0;
        for (uint32_t s = 0; s < vm().scriptCount(); ++s)
            for (int32_t i = 0; i < vm().commandCount(s); ++i) {
                const auto* c = vm().peekCommand(s, i - vm().commandIndex(s));
                if (!c || c->opcode != 105) continue;
                auto* const place = object(c->text(1));
                if (!place) continue;
                const auto at = place->getPosition();
                const bool clear = std::all_of(from.begin(), from.end(), [&](const auto& f) {
                    return std::hypot(at[0] - f.first[0], at[1] - f.first[1]) > f.second * 1.2f;
                });
                const float away = distance(*place);
                if (clear && (!best || away < nearest)) best = place, nearest = away;
            }
        return best;
    }
    // Out of reach of the police, who arrest a player that stands about.
    bool evade()
    {
        if (world().wantedLevel() <= 0) return false;
        Danger from;
        bool close = false;
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                auto* const npc = dynamic_cast<RetailNpc*>(entry);
                if (!npc || !npc->enabled() || !npc->sceneNode() || npc->isDead() || !npc->isCop()) continue;
                // As in observe(): one whose car has no scene node any more has no position.
                if (npc->getVehicle() && !g.session.npcVehicles().vehicle(*npc->getVehicle()).sceneNode()) continue;
                from.push_back({npc->getPosition(), 5000.f});
                close |= distance(*npc) < 2000;
            }
        auto* const place = close ? placeFarFrom(from) : nullptr;
        if (!place) return false;
        moveTo(*place);
        wait(5);
        return true;
    }

    // Away from every object the following WaitEscapes name, to a checkpoint that lies far enough.
    void escape()
    {
        Danger from;
        for (int32_t i = 0;; ++i) {
            const auto* c = vm().peekCommand(id, i);
            if (!c || (i > 0 && c->opcode != 101 && c->opcode != 99 && c->opcode != 22 && c->opcode != 23)) break;
            if (c->opcode != 101) continue;
            auto* target = &need(c->text(1));
            if (auto* const npc = dynamic_cast<RetailNpc*>(target); npc && !npc->enabled() && npc->getVehicle())
                target = &g.session.npcVehicles().vehicle(*npc->getVehicle());
            from.push_back({target->getPosition(), float(c->number(2))});
        }
        auto* const best = placeFarFrom(from);
        if (!best) fail("no checkpoint lies far enough from the pursuers");
        moveTo(*best);
        wait(30);
    }

    void race()
    {
        auto& now = g.session.scriptFlow().race();
        if (!now.playerCheckpoint || now.state != RetailScriptFlowRace::running) return frame();
        auto* const car = ownCar();
        if (!car) {
            for (const auto* c : commands())
                if ((c->opcode == 105 || c->opcode == 89) && object(c->text(c->opcode == 105 ? 2 : 1)))
                    enter(needCar(c->text(c->opcode == 105 ? 2 : 1)));
            if (!ownCar()) fail("the race runs without a car for the player");
            return;
        }
        const auto at = reinterpret_cast<RetailLevelObject*>(now.playerCheckpoint)->getPosition();
        car->setPosition({at[0], at[1], at[2] + 60});
        wait(8);
    }
    // The opponents, not the player, go along their paths.
    void loseRace()
    {
        auto& now = g.session.scriptFlow().race();
        for (int32_t i = 0; i < now.opponentCount && now.state == RetailScriptFlowRace::running; ++i) {
            const auto car = now.opponents.at(size_t(i));
            const auto path = world().vehiclePath(car);
            RetailScriptVec3 at{};
            if (!path || world().vehicleWaypoint(car) >= world().pathSize(path)) continue;
            if (!g.session.scriptFlowFacade().pathWaypoint(path, world().vehicleWaypoint(car), at)) continue;
            reinterpret_cast<RetailLevelObject*>(car)->setPosition({at.x, at.y, at.z + 60});
        }
        wait(8);
    }

    // How far the sight points past the target: to the side and up, in radians.
    std::array<float, 2> aimError(RetailLevelObject& target) const
    {
        const auto from = g.camera.position(), to = g.camera.lookAt(), at = target.getPosition();
        const auto angles = [&](float x, float y, float z) { return std::array<float, 2>{std::atan2(y, x), std::atan2(z, std::hypot(x, y))}; };
        const auto aim = angles(to[0] - from[0], to[1] - from[1], to[2] - from[2]);
        const auto wish = angles(at[0] - from[0], at[1] - from[1], at[2] - from[2]);
        return {std::remainder(aim[0] - wish[0], 6.2831853f), aim[1] - wish[1]};
    }
    // Finger drags over the open sight until the target is in its middle; the first one tells how far a drag turns.
    void aimAt(RetailLevelObject& target)
    {
        std::array<float, 2> drag{30, 30}, perPoint{0, 0};
        for (int i = 0; i < 8; ++i) {
            const auto before = aimError(target);
            if (std::hypot(before[0], before[1]) < 0.02f) return;
            if (i > 0)
                for (size_t axis = 0; axis < 2; ++axis)
                    drag[axis] = perPoint[axis] == 0 ? 0 : std::clamp(-before[axis] / perPoint[axis], -90.f, 90.f);
            const auto& screen = retailProcessDeviceScreen();
            const float x = float(screen.width) / 2, y = float(screen.height) / 2;
            touch(x, y, WM_LBUTTONDOWN);
            wait(1);
            for (int step = 1; step <= 6; ++step) {
                touch(x + drag[0] * float(step) / 6, y + drag[1] * float(step) / 6, WM_MOUSEMOVE);
                wait(1);
            }
            touch(x + drag[0], y + drag[1], WM_LBUTTONUP);
            wait(3);
            const auto after = aimError(target);
            for (size_t axis = 0; axis < 2; ++axis)
                if (std::fabs(drag[axis]) > 3) perPoint[axis] = std::remainder(after[axis] - before[axis], 6.2831853f) / drag[axis];
            trace(("aim off " + std::to_string(before[0]) + ' ' + std::to_string(before[1]) + ", then " + std::to_string(after[0]) + ' ' + std::to_string(after[1])).c_str());
        }
    }
    void photograph(RetailLevelObject& target)
    {
        if (!target.enabled() || !target.sceneNode()) return frame();
        if (seated() && !leave()) return;
        auto& weapons = *g.session.weaponManager();
        if (weapons.getCurrentWeapon()->weaponType() != 9) {
            weapons.unlockWeapon(9);
            weapons.setAmmo(weapons.getWeaponInList(9)->ammoType(), 20);
            g.session.playerWeaponHost().hudSwitchWeapon(9);
            g.session.playerWeaponHost().characterSwitchWeapon();
            wait(20);
        }
        static const std::array<std::array<float, 2>, 4> sides{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
        const auto& s = sides[photoSide % sides.size()];
        const auto before = command;
        const auto at = target.getPosition();
        const auto* kept = keptDistance();
        const float away = kept && kept->opcode == 100 ? (kept->number(2) + kept->number(3)) / 2.f : 250.f;
        player().setPosition({at[0] + away * s[0], at[1] + away * s[1], at[2]});
        player().turnToward(RetailActorHeadingPoint{at[0], at[1], at[2]});
        player().sceneNode()->root().updateAbsolutePosition(true);
        wait(5);
        if (g.hud.activeHud() != RetailHud::ActiveHud::camera) press({hudAttack}, 1);
        for (int i = 0; i < 40 && g.hud.activeHud() != RetailHud::ActiveHud::camera; ++i) frame();
        wait(20);
        if (g.menu.menuHost().depth() > 0) return;
        // PlayerTest's photo takes a target at distance * fov between 5000 and 30000: zoom in (Q) until it is.
        const auto& sight = g.session.host().controlManager().sniper();
        for (int i = 0; i < 60 && distance(target) * (sight.fov + 1) > 29000 && sight.fov > 6; ++i) {
            g.touch.message(g.window, WM_KEYDOWN, 'Q', 0);
            frame();
        }
        g.touch.message(g.window, WM_KEYUP, 'Q', 0);
        aimAt(target);
        for (int i = 0; i < 90 && !weapons.getCurrentWeapon()->isReady(false); ++i) frame();
        trace(("photo with fov " + std::to_string(sight.fov)).c_str());
        press({hudButton124});
        wait(20);
        press({hudButton120});
        wait(20);
        if (command == before) ++photoSide; // something stands between them
        trace("after the photo");
    }
    void driveBadly()
    {
        auto* car = ownCar();
        if (!car) {
            static std::set<const RetailVehicle*> tried;
            car = nearestCar(false, tried);
            if (!car) fail("no car to drive badly");
            tried.insert(car);
            enter(*car);
            return;
        }
        if (car->getHealth() > 60) car->applyDamage(20);
        else car->setHealth(car->getMaxHealth());
        wait(3);
    }
    void lockOn(RetailLevelObject& target)
    {
        if (!target.enabled()) return frame();
        const auto at = target.getPosition();
        const auto front = target.getFront();
        player().setPosition({at[0] + 200 * front[0], at[1] + 200 * front[1], at[2]});
        player().turnToward(RetailActorHeadingPoint{at[0], at[1], at[2]});
        player().sceneNode()->root().updateAbsolutePosition(true);
        wait(10);
        // The touch on the target (CameraManager::tappedTarget): the screen point whose ray passes nearest to it.
        const auto& frustum = g.session.boundary().cameraViewFrustum();
        if (!frustum) return frame();
        const auto now = target.getPosition();
        float nearest = 0, x = -1, y = -1;
        const auto& screen = retailProcessDeviceScreen();
        for (float sy = 40; sy < float(screen.height) - 40; sy += 4)
            for (float sx = 40; sx < float(screen.width) - 40; sx += 4) {
                const auto ray = retailVisibilityRayFromScreen(*frustum, int(sx), int(sy), screen.width, screen.height);
                std::array<float, 3> along{}, to{};
                float length = 0, dot = 0;
                for (size_t i = 0; i < 3; ++i) {
                    along[i] = ray[1][i] - ray[0][i];
                    to[i] = now[i] - ray[0][i];
                    length += along[i] * along[i];
                    dot += along[i] * to[i];
                }
                float off = 0;
                for (size_t i = 0; i < 3; ++i) off += std::pow(to[i] - along[i] * dot / length, 2.f);
                if (dot > 0 && (x < 0 || off < nearest)) nearest = off, x = sx, y = sy;
            }
        trace(("tap " + std::to_string(int(x)) + ' ' + std::to_string(int(y)) + ", off " + std::to_string(int(std::sqrt(nearest)))).c_str());
        if (x >= 0 && nearest < 50 * 50) tap(x, y);
        wait(3);
        trace(("after the tap, target flags " + std::to_string(target.flags()) + ", visible " +
               std::to_string(target.sceneNode() && target.sceneNode()->root().locallyVisible()) + ", player's target " +
               std::to_string(player().targetLocked) + ' ' + std::to_string(g.camera.mode) + ' ' +
               std::to_string(g.camera.target == retailPlayerCameraObject) + ", lock " +
               std::to_string(world().lockTarget() == handle(&target))).c_str());
        wait(30);
    }

    void stage(const RetailScriptCommand& c)
    {
        switch (c.opcode) {
        case 64:
        case 105: return checkpoint(c);
        case 86: return driveBadly();
        case 87: return hurt(need(c.text(1)));
        case 88:
        case 116: return photograph(need(c.text(1)));
        case 89: {
            auto& car = needCar(c.text(1));
            if (!car.enabled()) return frame();
            enter(car);
            return wait(5);
        }
        case 90: wanted(c.number(1)); return wait(5);
        case 91: return hurtTagged();
        case 101: return escape();
        case 104: return variant == "lost" && !failures ? loseRace() : race();
        case 108: return lockOn(need(c.text(1)));
        default: return frame();
        }
    }
    const RetailScriptCommand* waiting() const
    {
        const auto at = current();
        const auto* c = at ? vm().peekCommand(*at, 0) : nullptr;
        return c && waitsForPlayer(c->opcode) ? c : nullptr;
    }

    // Until `done`, or the script's end, or it stands. Returns how it went.
    std::string advance(const std::function<bool()>& done)
    {
        while (!over) {
            if (done && done()) return "reached";
            if (failures > expectedFailures + 1) return "failed";
            if (since > standsAfter) return "stands";
            if (frames > 90000) return "too long";
            if (answer()) continue;
            const auto* c = waiting();
            // A scene, a title, a fade: the script's own time.
            if ((!c || c->opcode == 90) && playable() && player().getHealth() > 0 && (follow() || evade())) continue;
            if (!c || !playable() || player().getHealth() <= 0) {
                frame();
                continue;
            }
            if (c->opcode != 104 && c->opcode != 88 && c->opcode != 116 && c->opcode != 101 && follow()) continue;
            trace("stage");
            stage(*c);
        }
        return "ended";
    }
    std::string play()
    {
        const auto outcome = advance({});
        if (outcome == "ended") after();
        return outcome;
    }
    // The end: the scripts that this one starts (3, UnlockScript) run or wait, and the player has the game back.
    void after()
    {
        const auto all = commands();
        for (int i = 0; i < 400; ++i) {
            if (!answer()) frame();
            if (i > 60 && playable()) break;
        }
        std::string next;
        for (const auto* c : all)
            if (c->opcode == 3) {
                if (vm().state(uint32_t(c->number(1))) == State::locked) fail("the ended script did not start script " + std::to_string(c->number(1)));
                next += (next.empty() ? "" : ", ") + std::to_string(c->number(1));
            }
        // OG-753: no text of the mission's conditions stays on the screen.
        if (g.session.host().mission()->registeredConditions() == 0)
            for (const int32_t slot : {retailMissionTimerSlot, retailStayWithinSlot})
                if (const char* left = g.menu.menuManager().getText(slot)) fail("menu text " + std::to_string(slot) + " stayed after the mission: " + left);
        say("the script ended; it started " + (next.empty() ? std::string("none") : next) + ", " + where());
    }

    std::string playVariant();

    void report(const std::string& outcome)
    {
        int32_t waits = 0;
        for (const auto* c : commands()) waits += c && waitsForPlayer(c->opcode);
        std::cout << name() << ": RESULT " << outcome << ", frames " << frames << ", stages " << stages.size() << " of " << waits
                  << ", highest command " << highest << " of " << vm().commandCount(id) - 1 << ", failures " << failures << ", cash "
                  << g.session.reviveHost().playerCash() << ", digest 0x" << std::hex << digest << std::dec << "\n"
                  << name() << ": END " << where() << ".\n" << std::flush;
    }
};

std::string ScriptCheck::playVariant()
{
    // Into the mission: its title is over and the script waits for the player in the open.
    const auto intoTheMission = [&] {
        const auto at = advance([&] {
            const auto* c = waiting();
            return g.session.host().mission()->getState() == 4 && vm().commandIndex(id) > 0 && c && playable() && !answerable();
        });
        if (at != "reached") fail("no point in the mission to start the case from (" + at + ')');
    };
    const auto until = [&](const char* what, int most, const std::function<bool()>& done) {
        for (int i = 0; !done(); ++i) {
            if (i == most) fail(std::string("no ") + what);
            frame();
        }
    };
    const auto takeCar = [&](bool moving) {
        std::set<const RetailVehicle*> tried;
        until("moment to play", 600, [&] { return playable(); });
        until("car to take", 6000, [&] {
            if (!playable()) {
                answer();
                return false;
            }
            if (auto* const car = nearestCar(moving, tried); car && distance(*car) < 8000) {
                tried.insert(car);
                enter(*car);
            } else if (frames - lastRoad > 240) toNextRoad();
            return ownCar() != nullptr;
        });
    };
    const auto die = [&] {
        keepWell = false;
        player().damageDisabled = false;
        player().setHealth(1);
        player().applyDamage(1000, nullptr, true);
        until("failure screen after the death", 900, [&] { return failures == 1; });
        keepWell = true;
    };
    if (variant == "lost") {
        expectedFailures = 1;
    } else if (variant == "death") {
        expectedFailures = 1;
        intoTheMission();
        die();
    } else if (variant == "death-in-scene") {
        // OG-747: script 84 (the end of the scene) waits for 80, both children of this script.
        expectedFailures = 1;
        if (advance([&] { return vm().state(84) == State::waitingForChild; }) != "reached") fail("script 84 never waited for its child");
        die();
        for (int i = 0; i < 1200 && g.session.failureState(); ++i) answer();
        for (int i = 0; i < 120; ++i) {
            frame();
            if (vm().state(84) != State::locked) fail("script 84 runs again beside the failure script (OG-747)");
        }
    } else if (variant == "arrest" || variant == "arrest-refused" || variant == "arrest-seated") {
        expectedFailures = 1;
        intoTheMission();
        if (variant == "arrest-seated") {
            std::set<const RetailVehicle*> tried;
            while (!ownCar()) {
                auto* const car = nearestCar(false, tried);
                if (!car) fail("no car to be arrested in");
                tried.insert(car);
                enter(*car);
            }
        } else if (seated() && !leave()) fail("the player does not leave the car");
        g.session.reviveHost().setPlayerCash(20000);
        const auto rounds = [&] {
            int32_t unlocked = 0;
            for (int32_t type = 1; type <= 9; ++type) unlocked += !g.session.weaponManager()->getWeaponInList(type)->isLocked();
            return unlocked;
        };
        g.session.weaponManager()->unlockWeapon(1);
        const auto weaponsBefore = rounds();
        wanted(3);
        for (int i = 0; failures == 0 || answerable(); ++i) {
            if (i == 12000) fail("no arrest");
            // To some places nobody comes: on to the next road then.
            if (failures == 0 && i % 2400 == 2399) toNextRoad();
            if (failures == 0 && !ownCar() && i % 240 == 239) meetPoliceman();
            if (failures == 0 && world().wantedLevel() < 3) wanted(3);
            if (failures == 0 || !answer()) frame();
        }
        // Revive takes the money and then offers the bribe.
        for (int i = 0; i < 900 && (bribes == 0 || answerable()); ++i)
            if (!answer()) frame();
        wait(60);
        const int32_t cash = g.session.reviveHost().playerCash();
        say("arrested with " + std::to_string(crewOut) + " policemen out of their cars, bribes offered " + std::to_string(bribes) +
            ", cash 20000 to " + std::to_string(cash) + ", weapons " + std::to_string(weaponsBefore) + " to " + std::to_string(rounds()));
        const bool refused = variant == "arrest-refused";
        if (bribes != 1 || (refused ? rounds() >= weaponsBefore : cash >= 20000 || rounds() != weaponsBefore))
            fail("the arrest did not go as answered");
    } else if (variant == "crew") {
        intoTheMission();
        wanted(3);
        until("policeman getting out of his car", 6000, [&] {
            if (g.session.failureState()) fail("arrested before a policeman got out of his car");
            if (world().wantedLevel() < 3) wanted(3);
            if (frames % 60 == 0) meetPoliceCar();
            return crewOut > 0;
        });
        say("a policeman got out of his car");
        wanted(0);
    } else if (variant == "leave") {
        if (advance([&] { return ownCar() && playable() && waiting() && waiting()->opcode == 105; }) != "reached") fail("never seated");
        auto* const car = ownCar();
        if (!leave()) fail("the player does not leave the car");
        say("left the car");
        wait(60);
        if (!enter(*car)) fail("the player does not get back into the car");
        say("got back into it");
    } else if (variant == "seated") {
        // To the mission's start in a car.
        takeCar(false);
        say("goes to the start by car");
    } else if (variant == "timeout") {
        // OG-753: the time a condition of this script gives runs out: seen on the screen, one failure, then the script again.
        expectedFailures = 1;
        advance([&] {
            if (g.session.host().mission()->getState() != 4 || !waiting()) return false;
            for (int32_t back = -1; vm().commandIndex(id) + back >= 0; --back) {
                const auto* c = vm().peekCommand(id, back);
                if (!c || c->opcode == 68) return false;
                if (c->opcode == 73 || c->opcode == 74 || c->opcode == 117) return true;
            }
            return false;
        });
        std::string last;
        for (int i = 0; i < 6000 && failures == 0; ++i) {
            if (const char* text = g.menu.menuManager().getText(retailMissionTimerSlot)) last = text;
            if (!answer()) frame();
        }
        if (failures != 1) fail("the timer did not end the mission");
        if (last.rfind("00:00", 0) != 0) fail("the timer did not run down on the screen: " + last);
        say("the timer ended the mission, last shown " + last);
        since = 0; // the wait was wanted
    } else if (variant == "traffic") {
        intoTheMission();
        takeCar(true);
        say("took a car out of the traffic");
    } else {
        throw std::runtime_error("There is no case " + variant + '.');
    }
    const auto outcome = advance({});
    if (outcome != "ended") return outcome;
    after();
    return failures == expectedFailures ? outcome : "ended with " + std::to_string(failures) + " failures";
}
}

SessionScriptCheckRequest parseSessionScriptCheck(const std::string& text)
{
    SessionScriptCheckRequest request;
    const auto colon = text.find(':');
    const std::string number = text.substr(0, colon);
    if (number.empty() || number.size() > 4 || number.find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("--session-script-smoke-test expects <script>[:<case>].");
    request.script = std::stoi(number);
    if (colon != std::string::npos) request.variant = text.substr(colon + 1);
    return request;
}

void writeSessionScriptSave(ResourceFileSystem& assets, int32_t script)
{
    // The scripts 48 to 51 play in the prison (PlayerTest's context 1).
    const int32_t context = script >= 48 && script <= 51 ? 1 : 0;
    const std::unique_ptr<IFileStream> shipped(assets.openResource(retailSaveFilename));
    if (!shipped || !shipped->size()) throw std::runtime_error("The game data has no Gangstar2.sav to continue.");
    SaveBytes bytes(static_cast<size_t>(shipped->size()));
    shipped->seek(0);
    if (shipped->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read the game data's Gangstar2.sav.");
    auto blocks = decodeRetailSave(bytes);
    const auto block = [&](int32_t id) {
        const auto found = std::find_if(blocks.begin(), blocks.end(), [&](const SaveBlock& b) { return b.id == id; });
        if (found == blocks.end())
            throw std::runtime_error("The game data's Gangstar2.sav has no block " + std::to_string(id) + '.');
        return found;
    };
    block(12)->value = context;
    const auto at = block(15) - blocks.begin();
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [](const SaveBlock& b) { return b.id == 15; }), blocks.end());
    blocks.insert(blocks.begin() + at, SaveBlock{15, SavePair{script, context}});
    assets.replaceSaveFile(retailSaveFilename, encodeRetailSave(blocks));
}

bool sessionScriptRuns(RetailWorldSession& session, int32_t script)
{
    const auto& vm = session.host().scripts()->vm();
    return uint32_t(script) < vm.scriptCount() && vm.state(uint32_t(script)) != State::locked;
}

void runSessionScriptCheck(const SessionInputSmoke& game, const SessionScriptCheckRequest& request,
                           const std::function<void(bool)>& draws, const std::function<uint64_t()>& frameDigest)
{
    ScriptCheck(game, request, draws, frameDigest).run();
}
