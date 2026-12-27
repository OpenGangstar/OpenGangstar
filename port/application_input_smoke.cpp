#include "application_input_smoke.h"

#include "StateMachine.h"
#include "menu_navigation.h"
#include "menu_runtime.h"
#include "menu_runtime_fx.h"
#include "retail_application.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_player_object.h"
#include "win32_touch.h"
#include "world_session.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr int kindGameplay = 1, kindBlockingTutorial = 2, kindFailure = 7, kindInGameMenu = 16;

enum class Control {
    forward, left, right, backward, gas, brake, car, attack, weapon, lock, back, menu, confirm, radio, station,
    menuUp, menuDown, menuLeft, menuRight, previousPage, nextPage // OG-705
};

// One player's hands on one device.
class Hands {
public:
    explicit Hands(const SessionInputSmoke& game) : game(game) {}
    virtual ~Hands() = default;
    virtual const char* name() const = 0;
    virtual void hold(Control control, bool down) = 0;

protected:
    const SessionInputSmoke& game;
};

class Keys final : public Hands {
public:
    using Hands::Hands;
    const char* name() const override { return "keys"; }
    void key(WPARAM code, bool down)
    {
        game.touch.message(game.window, down ? WM_KEYDOWN : WM_KEYUP, code, 0);
        if (down) sent.insert(code);
        else sent.erase(code);
    }
    void focusLost()
    {
        game.touch.message(game.window, WM_KILLFOCUS, 0, 0);
        sent.clear();
    }
    std::set<WPARAM> sent; // the keys whose last message was WM_KEYDOWN
    void hold(Control control, bool down) override
    {
        static const std::map<Control, WPARAM> codes{
            {Control::forward, 'W'}, {Control::left, 'A'}, {Control::right, 'D'}, {Control::backward, 'S'}, {Control::gas, 'W'},
            {Control::brake, 'S'}, {Control::car, 'E'}, {Control::attack, 'F'}, {Control::weapon, VK_TAB}, {Control::lock, 'Q'},
            {Control::back, VK_ESCAPE}, {Control::menu, VK_APPS}, {Control::confirm, VK_RETURN}, {Control::radio, 'R'},
            {Control::station, VK_OEM_6}, {Control::menuUp, VK_UP}, {Control::menuDown, VK_DOWN}, {Control::menuLeft, VK_LEFT},
            {Control::menuRight, VK_RIGHT}, {Control::previousPage, VK_PRIOR}, {Control::nextPage, VK_NEXT}};
        key(codes.at(control), down);
    }
};

class Pad final : public Hands {
public:
    using Hands::Hands;
    const char* name() const override { return "pad"; }
    XINPUT_GAMEPAD state{};
    void apply() { game.touch.updateGamepad(state); }
    void hold(Control control, bool down) override
    {
        const SHORT full = down ? 32767 : 0;
        static const std::map<Control, WORD> buttons{
            {Control::car, WORD(XINPUT_GAMEPAD_A)}, {Control::confirm, WORD(XINPUT_GAMEPAD_A)}, {Control::attack, WORD(XINPUT_GAMEPAD_Y)},
            {Control::weapon, WORD(XINPUT_GAMEPAD_RIGHT_SHOULDER)}, {Control::lock, WORD(XINPUT_GAMEPAD_X)},
            {Control::back, WORD(XINPUT_GAMEPAD_B)}, {Control::menu, WORD(XINPUT_GAMEPAD_START)},
            {Control::radio, WORD(XINPUT_GAMEPAD_DPAD_UP)}, {Control::station, WORD(XINPUT_GAMEPAD_DPAD_RIGHT)},
            {Control::menuUp, WORD(XINPUT_GAMEPAD_DPAD_UP)}, {Control::menuDown, WORD(XINPUT_GAMEPAD_DPAD_DOWN)},
            {Control::menuLeft, WORD(XINPUT_GAMEPAD_DPAD_LEFT)}, {Control::menuRight, WORD(XINPUT_GAMEPAD_DPAD_RIGHT)},
            {Control::previousPage, WORD(XINPUT_GAMEPAD_LEFT_SHOULDER)}, {Control::nextPage, WORD(XINPUT_GAMEPAD_RIGHT_SHOULDER)}};
        switch (control) {
        case Control::forward: state.sThumbLY = full; break;
        case Control::backward: state.sThumbLY = SHORT(-full); break;
        case Control::right: state.sThumbLX = full; break;
        case Control::left: state.sThumbLX = SHORT(-full); break;
        case Control::gas: state.bRightTrigger = down ? 255 : 0; break;
        case Control::brake: state.bLeftTrigger = down ? 255 : 0; break;
        default:
            if (down) state.wButtons |= buttons.at(control);
            else state.wButtons &= WORD(~buttons.at(control));
        }
        apply();
    }
};

class Walkthrough {
public:
    Walkthrough(const SessionInputSmoke& game, Hands& hands) : g(game), hands(hands) {}

    [[noreturn]] void fail(const std::string& what) const
    {
        throw std::runtime_error(std::string("Session keys smoke (") + hands.name() + "): " + what);
    }
    void say(const std::string& what) const
    {
        std::cout << "Session keys smoke (" << hands.name() << "): " << what << ".\n" << std::flush;
    }
    void run(int count) { for (int i = 0; i < count; ++i) g.step(); }
    int until(const char* what, int limit, const std::function<bool()>& done)
    {
        for (int i = 0; i < limit; ++i) {
            if (done()) return i;
            g.step();
        }
        fail(std::string("no ") + what + " after " + std::to_string(limit) + " frames (" + state() + ").");
    }
    std::string state() const
    {
        std::string text = playable() ? "playable" : "not playable";
        if (g.hud.isLocked()) text += ", HUD locked";
        if (controls().isLocked()) text += ", controls locked";
        if (g.session.host().inCinematic()) text += ", cinematic";
        return text + (seated() ? ", seated" : ", on foot") + ", car state " + std::to_string(player().carState().carState) +
               ", flags " + std::to_string(player().flags240()) + ", handler " + std::to_string(int(controls().active())) +
               ", menu depth " + std::to_string(g.menu.menuHost().depth()) +
               (g.menu.menuHost().depth() > 0 ? " " + g.menu.menuHost().currentStateName() : std::string());
    }
    void press(Control control, int frames = 3)
    {
        hands.hold(control, true);
        run(frames);
        hands.hold(control, false);
        run(3);
    }
    bool top(int kind) const
    {
        StateBase* const state = retailStateMachineTop(g.states);
        return state && state->isKindOf(kind);
    }
    RetailPlayerObject& player() const
    {
        auto* const player = g.session.player().get(); // not a share: the world owns it
        if (!player) fail("no PlayerTest.");
        return *player;
    }
    RetailControlManager& controls() const { return g.session.host().controlManager(); }
    RetailWeaponManager& weapons() const { return *g.session.weaponManager(); }
    bool playable() const
    {
        return top(kindGameplay) && g.hud.isVisible() && !g.hud.isLocked() && !controls().isLocked() &&
               !g.session.host().inCinematic();
    }
    bool seated() const { return (player().flags240() & RetailPlayer::inVehicleFlag) != 0; }
    static float distance(const std::array<float, 3>& a, const std::array<float, 3>& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
    std::array<float, 3> at() const { return player().getPosition(); }
    void tap(const char* button)
    {
        const auto centre = g.menu.centreOf(button);
        if (!centre) fail(std::string("the menu shows no ") + button + '.');
        RECT client{};
        GetClientRect(g.window, &client);
        const POINT point = g.touch.clientPoint(float(centre->first), float(centre->second), client);
        const auto where = MAKELPARAM(int(point.x), int(point.y));
        g.touch.message(g.window, WM_LBUTTONDOWN, MK_LBUTTON, where);
        run(3);
        g.touch.message(g.window, WM_LBUTTONUP, 0, where);
        run(1);
    }

    // Script 17's cinematics, dialogs and captions, by the back and confirm controls alone.
    void opening(const std::function<void()>& firstCinematic = {})
    {
        int skipped = 0, confirmed = 0, steady = 0;
        for (int waited = 0; steady < 30; ++waited) {
            if (waited > 6000) fail("the opening did not end.");
            if (g.session.scriptManagerHost().skipButton().isVisible()) {
                if (!skipped && firstCinematic) firstCinematic();
                hands.hold(Control::back, true);
                run(3);
                hands.hold(Control::back, false);
                until("end of the skipped cinematic", 60, [&] { return !g.session.scriptManagerHost().skipButton().isVisible(); });
                if (top(kindInGameMenu)) fail("the skip also opened the pause menu.");
                ++skipped;
            } else if (waited % 30 == 29 && top(kindInGameMenu)) {
                press(Control::menu); // OG-724: a soak's loss of the focus opened it, and confirm goes deeper into it
            } else if (waited % 30 == 29 && !playable()) {
                press(Control::confirm);
                ++confirmed;
            } else {
                g.step();
            }
            steady = playable() ? steady + 1 : 0;
        }
        if (!skipped || !confirmed) fail("the opening had nothing to skip or confirm.");
        say("the opening skipped " + std::to_string(skipped) + " and confirmed " + std::to_string(confirmed) + " times");
    }

    // Holds a direction and answers the movement.
    std::array<float, 3> walk(Control direction, int frames)
    {
        const auto start = at();
        hands.hold(direction, true);
        run(frames);
        const auto end = at();
        return {end[0] - start[0], end[1] - start[1], 0};
    }
    void standing(const char* when)
    {
        // PlayerTest +0xf0's movement mode (2 walks, 4 runs), not the position: a passer-by can push the player.
        until((std::string("standing player ") + when).c_str(), 20, [&] { return (player().flags240() & 6u) == 0; });
        for (int i = 0; i < 20; ++i) {
            run(1);
            if ((player().flags240() & 6u) || player().movementKeys != std::array<bool, 4>{} || g.hud.component(hudAnalogStick)->isUsed())
                fail(std::string("the player still walks ") + when + '.');
        }
    }

    void walking()
    {
        home = at();
        const auto ahead = walk(Control::forward, 25);
        hands.hold(Control::forward, false);
        standing("after the forward key was let go");
        const auto side = walk(Control::right, 25);
        hands.hold(Control::right, false);
        standing("after the right key was let go");
        const float a = std::hypot(ahead[0], ahead[1]), b = std::hypot(side[0], side[1]);
        if (a < 100 || b < 100) fail("the player walked " + std::to_string(a) + " and " + std::to_string(b) + " units only.");
        const float cosine = (ahead[0] * side[0] + ahead[1] * side[1]) / (a * b);
        if (cosine > 0.7f) fail("right did not turn the player.");
        say("walked " + std::to_string(int(a)) + " units ahead and " + std::to_string(int(b)) + " to the side");
        if (auto* const pad = dynamic_cast<Pad*>(&hands)) {
            player().setPosition(home);
            run(5);
            const auto start = at();
            pad->state.sThumbLY = 14000; // under half way past the dead zone: a walk, not a run
            pad->apply();
            run(25);
            pad->state.sThumbLY = 0;
            pad->apply();
            const float slow = distance(start, at());
            if (slow < 20 || slow > a * 0.8f) fail("half a stick moved " + std::to_string(slow) + " units, a full one " + std::to_string(a) + '.');
            standing("after half a stick was let go");
        }
        // The camera: a drag with the right mouse button, or the right stick.
        const auto look = [&] {
            const auto& from = g.camera.position();
            const auto& to = g.camera.lookAt();
            return std::atan2(to[1] - from[1], to[0] - from[0]);
        };
        const float before = look();
        if (auto* const pad = dynamic_cast<Pad*>(&hands)) {
            pad->state.sThumbRX = 32767;
            pad->apply();
            run(15);
            pad->state.sThumbRX = 0;
            pad->apply();
        } else {
            g.touch.message(g.window, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(400, 200));
            for (int i = 1; i <= 15; ++i) {
                g.touch.message(g.window, WM_MOUSEMOVE, MK_RBUTTON, MAKELPARAM(400 + 12 * i, 200));
                run(1);
            }
            g.touch.message(g.window, WM_RBUTTONUP, 0, MAKELPARAM(580, 200));
        }
        run(1);
        const float turn = std::fabs(std::remainder(look() - before, 6.2831853f));
        if (turn < 0.2f) fail("the camera turned by " + std::to_string(turn) + " only.");
        say("turned the camera by " + std::to_string(int(turn * 57.3f)) + " degrees");
        // The focus goes away with a direction held: the window sends no key release.
        player().setPosition(home);
        (void)walk(Control::forward, 10);
        g.touch.message(g.window, WM_KILLFOCUS, 0, 0);
        standing("after the focus was lost");
        hands.hold(Control::forward, false);
        // A lock with a direction held (which, as in the original, clears the movement keys and leaves the walk cycle to
        // whoever locked): the direction goes on after it, unless it was let go under the lock.
        player().setPosition(home);
        (void)walk(Control::forward, 10);
        controls().lock();
        run(10);
        if (player().movementKeys != std::array<bool, 4>{}) fail("a movement key is down under a control lock.");
        controls().unlock();
        player().setPosition(home);
        const auto from = at();
        run(20);
        if (distance(from, at()) < 60) fail("the held direction did not go on after the lock.");
        controls().lock();
        run(5);
        hands.hold(Control::forward, false);
        run(5);
        controls().unlock();
        standing("after a release under a lock");
        say("focus loss and a control lock left no direction held");
    }

    // The pause with a direction held and let go inside the menu, and one held all the way.
    void pause()
    {
        for (const bool letGo : {true, false}) {
            player().setPosition(home);
            (void)walk(Control::forward, 10);
            hands.hold(letGo ? Control::menu : Control::back, true);
            run(3);
            hands.hold(letGo ? Control::menu : Control::back, false);
            until("pause menu", 60, [&] {
                auto& host = g.menu.menuHost();
                return top(kindInGameMenu) && host.depth() > 0 && host.currentStateName() == "Map";
            });
            run(20);
            pausedDepth = g.menu.menuHost().depth();
            const auto frozen = at();
            if (letGo) hands.hold(Control::forward, false);
            run(10);
            if (distance(frozen, at()) > 0) fail("the player moved under the pause menu.");
            tap("btnBack");
            until("end of the pause", 200, [&] { return playable(); });
            if (letGo) standing("after a release in the pause menu");
            else {
                const auto from = at();
                run(20);
                if (distance(from, at()) < 60) fail("the held direction did not go on after the pause.");
                hands.hold(Control::forward, false);
                standing("after the pause");
            }
        }
        say("paused with the menu and the back control, resumed");
    }

    // A caption closed by the confirm control in the frame of the pause control, which goes down and up in one frame: the
    // pause waits for the caption (GSInGameMenu::update 0x2e27ee), and the press is not lost. The mouse moves meanwhile.
    int pausedDepth = 0;
    void pauseOverCaption()
    {
        auto& host = g.menu.menuHost();
        g.menu.menuManager().setTutorialIds(12422, 12423);
        g.menu.menuManager().push("Tutorial", true);
        run(50);
        if (!g.menu.centreOf("btnClose")) fail("the caption has no close button.");
        hands.hold(Control::confirm, true);
        run(1);
        hands.hold(Control::back, true);
        hands.hold(Control::back, false);
        for (int i = 0; i < 6; ++i) {
            run(1);
            g.touch.message(g.window, WM_MOUSEMOVE, 0, MAKELPARAM(400 + i, 200));
        }
        hands.hold(Control::confirm, false);
        run(60);
        if (!top(kindInGameMenu) || host.depth() != pausedDepth || host.currentStateName() != "Map")
            fail("the pause over a caption is not the plain pause (" + state() + ", page " +
                 (host.depth() > 0 ? host.currentStateName() : std::string("none")) + ", plain depth " + std::to_string(pausedDepth) + ").");
        press(Control::menu);
        until("end of the pause over a caption", 200, [&] { return playable() && host.depth() == pausedDepth - 1; });
        say("paused over a caption that was being closed");
    }

    // OG-705: the other way round: the confirm control comes while the Back key is down, and the window loses the focus,
    // which lifts both. The pause must not close under its menu.
    void confirmDuringPauseKey(int frames)
    {
        auto& host = g.menu.menuHost();
        g.menu.menuManager().setTutorialIds(12422, 12423);
        g.menu.menuManager().push("Tutorial", true);
        run(50);
        hands.hold(Control::back, true);
        run(frames);
        hands.hold(Control::confirm, true);
        run(frames ? 2 : 1);
        g.touch.message(g.window, WM_KILLFOCUS, 0, 0);
        run(2);
        hands.hold(Control::confirm, false);
        hands.hold(Control::back, false);
        run(60);
        if (!top(kindInGameMenu) || host.depth() == 0 || host.currentStateName() != "Map")
            fail("a pause with the confirm control during its key is not a pause (" + state() + ").");
        press(Control::menu);
        until("end of that pause", 200, [&] { return playable(); });
        for (int tries = 0; host.depth() > 0; ++tries) {
            if (tries == 6) fail("the captions under a pause do not close (" + state() + ").");
            press(Control::confirm);
            run(40);
        }
        say("paused with the confirm control " + std::to_string(frames) + " frames after the key");
    }

    void equip(int32_t type)
    {
        weapons().unlockWeapon(type);
        weapons().setAmmo(weapons().getWeaponInList(type)->ammoType(), 200);
        g.session.playerWeaponHost().hudSwitchWeapon(type);
        g.session.playerWeaponHost().characterSwitchWeapon();
        run(40);
        weapons().getCurrentWeapon()->setClip(5); // no reload while the shots are counted
    }
    int32_t weaponType() const { return weapons().getCurrentWeapon()->weaponType(); }

    void fight()
    {
        player().setPosition(home);
        run(10);
        equip(1);
        const auto clip = weapons().getCurrentWeapon()->clip();
        press(Control::attack);
        run(20);
        if (weapons().getCurrentWeapon()->clip() >= clip) fail("the attack control did not fire the gun.");
        if (controls().onFoot().attackState != 0) fail("the attack stayed pressed after its release.");
        const auto second = weapons().getCurrentWeapon()->clip();
        if (dynamic_cast<Keys*>(&hands)) { // a pad is read once per frame, a key can go down and up between two
            hands.hold(Control::attack, true);
            hands.hold(Control::attack, false);
            run(25);
            if (weapons().getCurrentWeapon()->clip() >= second) fail("a press between two frames was lost.");
        }
        weapons().unlockWeapon(2);
        weapons().setAmmo(weapons().getWeaponInList(2)->ammoType(), 200);
        const auto type = weaponType();
        press(Control::weapon);
        until("weapon change", 40, [&] { return weaponType() != type; });
        const auto lockBefore = g.session.host().playerCameraHost().playerTarget(retailPlayerCameraObject);
        press(Control::lock); // no target near: only that the event reaches PlayerTest::toggleLock without harm
        press(Control::lock);
        say("fired weapon 1 (clip " + std::to_string(clip) + " to " + std::to_string(second) + "), changed to weapon " +
            std::to_string(weaponType()) + (lockBefore == retailCameraNull ? ", no target" : ", a target"));
    }

    void sight()
    {
        player().setPosition(home);
        equip(8);
        (void)walk(Control::forward, 10); // out of a run, which ends before the sight opens
        press(Control::attack);
        until("sight", 40, [&] { return g.hud.activeHud() == RetailHud::ActiveHud::sniper; });
        hands.hold(Control::forward, false);
        run(30);
        if (player().flags240() & 6u) fail("the player runs on behind the sight.");
        if (top(kindBlockingTutorial) || g.menu.centreOf("btnClose")) {
            press(Control::confirm, 4);
            until("closed sight caption", 90, [&] { return playable() && !g.menu.centreOf("btnClose"); });
        }
        run(20);
        const auto front = player().getFront();
        if (auto* const keys = dynamic_cast<Keys*>(&hands)) {
            const auto fov = controls().sniper().fov;
            for (int i = 0; i < 6; ++i) { keys->key('D', true); keys->key('Q', true); run(1); }
            keys->key('D', false);
            keys->key('Q', false);
            run(2);
            if (controls().sniper().fov != fov - 6) fail("Q did not zoom once for each repeat.");
        } else {
            auto& pad = dynamic_cast<Pad&>(hands);
            pad.state.sThumbRX = 32767;
            pad.apply();
            run(8);
            pad.state.sThumbRX = 0;
            pad.apply();
            run(2);
        }
        const auto turned = player().getFront();
        if (front[0] * turned[0] + front[1] * turned[1] > 0.9999f) fail("the sight did not turn.");
        const auto clip = weapons().getCurrentWeapon()->clip();
        press(Control::attack);
        run(30);
        if (weapons().getCurrentWeapon()->clip() >= clip) fail("the sniper rifle did not fire.");
        hands.hold(Control::back, true);
        for (int i = 0; i < 3; ++i) {
            g.step();
            if (g.touch.getTouchIDList().count > 1) fail("the way out of the sight was the Android Back key's touch too.");
        }
        hands.hold(Control::back, false);
        run(3);
        until("way out of the sight", 40, [&] { return g.hud.activeHud() == RetailHud::ActiveHud::walking; });
        run(30);
        if (!playable()) fail("the way out of the sight did more than that.");
        standing("after the sight");
        equip(1);
        say("aimed, turned, fired and left the sight");
    }

    RetailVehicle* nearestCar(const std::vector<const RetailVehicle*>& except = {}) const
    {
        RetailVehicle* car = nullptr;
        float nearest = 0;
        for (auto* entry = g.session.loader().manager()->lists().first(0); entry; entry = entry->next()) {
            auto* const candidate = dynamic_cast<RetailVehicle*>(entry);
            if (!candidate || !candidate->sceneNode() || !candidate->body() || candidate->isDead() || candidate->driverObject() ||
                !candidate->pooledScene().leftDoor || candidate->getSpeed() > 1 ||
                std::find(except.begin(), except.end(), candidate) != except.end())
                continue;
            const float away = distance(candidate->getPosition(), at());
            if (!car || away < nearest) car = candidate, nearest = away;
        }
        return car;
    }

    // The first drive's captions cover the Radio until their btnClose.
    void radioShown()
    {
        for (int captions = 0; captions < 6 && !g.hud.componentVisible(hudRadio); ++captions) {
            if (g.menu.centreOf("btnClose")) {
                press(Control::confirm, 4);
                say("closed a caption in the car");
            }
            run(15);
        }
        if (!g.hud.componentVisible(hudRadio) || !playable()) fail("the HUD shows no Radio.");
    }

    void takeCar()
    {
        // The street is alive: a passing car can knock the player over beside the door, so there are a few cars to try.
        std::vector<const RetailVehicle*> tried;
        for (int tries = 0; !seated(); ++tries) {
            if (tries == 5) fail("the car control never seated the player (" + state() + ").");
            until("player on his feet", 600, [&] { return playable(); });
            auto* const found = nearestCar(tried);
            if (!found) fail("no empty car.");
            auto& empty = *found;
            tried.push_back(&empty);
            const auto door = empty.pooledScene().leftDoor->absolute();
            const auto right = empty.getRight();
            player().setPosition({door[12] + 75.f * right[0], door[13] + 75.f * right[1], door[14] + 75.f * right[2]});
            for (int i = 0; i < 60 && !g.hud.componentVisible(hudEnterCar); ++i) run(1);
            if (!playable()) continue;
            press(Control::car);
            const auto entering = [&] { return (player().flags240() & 0x1000u) || player().carState().carState != 0; };
            if (!entering() && playable()) fail("the car control did not start the walk to the car.");
            // The last car state ends some frames before the player counts as seated.
            for (int i = 0, idle = 0; i < 900 && !seated() && idle < 60; ++i) {
                run(1);
                idle = entering() ? 0 : idle + 1;
            }
        }
        until("end of the car entry", 200, [&] { return player().carState().carState == 0 && playable(); });
    }

    void drive()
    {
        takeCar();
        auto& car = g.session.npcVehicles().vehicle(*player().getVehicle());
        if (!g.hud.drivingActive()) fail("no driving HUD in the car.");
        const auto start = car.getPosition();
        hands.hold(Control::gas, true);
        run(20);
        // How far the car's front turns towards the driver's right (front x up) while a side is held, once the turn
        // before it has worn off.
        const auto steer = [&](Control side) {
            hands.hold(side, true);
            run(12);
            const auto before = car.getFront();
            run(15);
            hands.hold(side, false);
            const auto after = car.getFront();
            return after[0] * before[1] - after[1] * before[0];
        };
        const float right0 = steer(Control::right), left0 = steer(Control::left);
        if (right0 < 0.02f || left0 > -0.02f)
            fail("the steering turned the car by " + std::to_string(right0) + " and " + std::to_string(left0) + '.');
        run(5);
        hands.hold(Control::gas, false);
        const float top = car.getSpeed();
        hands.hold(Control::brake, true);
        const auto stopped = until("stop", 300, [&] { return car.getSpeed() < 3.f; });
        hands.hold(Control::brake, false);
        run(10);
        const float driven = distance(start, car.getPosition());
        if (top < 15 || driven < 300) fail("the car drove " + std::to_string(driven) + " units at " + std::to_string(top) + " km/h.");
        say("drove " + std::to_string(int(driven)) + " units, " + std::to_string(int(top)) + " km/h, stopped after " + std::to_string(stopped) + " frames");

        radioShown();
        const auto station = g.sound.radioStationIndex();
        press(Control::station);
        run(5);
        if (g.sound.radioStationIndex() == station) fail("the station did not change.");
        radioShown();
        const bool on = g.sound.radioOn();
        press(Control::radio);
        run(5);
        if (g.sound.radioOn() == on)
            fail(std::string("the radio toggle did nothing (radio ") + (on ? "on" : "off") + ", toggle " +
                 (g.hud.componentVisible(hudRadioToggle) ? "shown, " : "hidden, ") +
                 (g.hud.radioToggleToggled() ? "toggled" : "not toggled") + ").");
        press(Control::radio);
        run(5);
        if (g.sound.radioOn() != on) fail("the radio toggle did not undo itself.");
        if (g.hud.componentVisible(hudButton48) || g.hud.componentVisible(hudButton92) || g.hud.componentVisible(hudButton100)) {
            weapons().getCurrentWeapon()->setClip(5);
            const auto clip = weapons().getCurrentWeapon()->clip();
            press(Control::attack, 6);
            run(10);
            if (weapons().getCurrentWeapon()->clip() >= clip) fail("the attack control did not fire from the car.");
            say("changed the station, toggled the radio and fired from the car");
        } else {
            fail("the driving HUD shows no attack button with weapon 1 in hand.");
        }
        // Out with a direction held: it steers until the player is out and walks him from there, with no new press.
        press(Control::car);
        hands.hold(Control::left, true);
        until("way out of the car", 900, [&] { return !seated() && player().carState().carState == 0 && playable(); });
        const auto from = at();
        run(25);
        if (distance(from, at()) < 60) fail("the direction held on the way out does not walk the player.");
        hands.hold(Control::left, false);
        standing("after the car");
        say("left the car and walked on");
    }

    void all()
    {
        player().damageDisabled = true; // the street fights back, and a death has no part here
        walking();
        pause();
        pauseOverCaption();
        for (const int frames : {0, 3}) confirmDuringPauseKey(frames);
        fight();
        sight();
        drive();
    }

private:
    const SessionInputSmoke& g;
    Hands& hands;
    std::array<float, 3> home{};
};

// ---------------------------------------------------------------- OG-705: the menus

// One device on the menus of the running game. A press counts when the finger it makes presses the focused button of the
// movie; what the button then does is checked by the page it leads to.
class MenuHands {
public:
    MenuHands(const SessionInputSmoke& game, Hands& hands, Walkthrough& walk) : g(game), hands(hands), w(walk) {}

    std::string page() const
    {
        auto& host = g.menu.menuHost();
        return host.depth() > 0 ? host.currentStateName() : std::string();
    }
    MenuKeyNavigation& keys() const { return g.menu.keys(); }
    static std::string shortName(const std::string& path) { return path.substr(path.rfind('.') + 1); }
    void use(Control control)
    {
        hands.hold(control, true);
        w.run(1);
        hands.hold(control, false);
        w.run(1);
    }
    std::string layout() const
    {
        auto& host = g.menu.menuHost();
        std::string text = page() + ' ' + std::to_string(host.sfxVolume()) + ' ' + std::to_string(host.musicVolume());
        for (const auto& button : keys().buttons())
            text += ' ' + button.path + ',' + std::to_string(button.x) + ',' + std::to_string(button.y);
        return text;
    }
    const void* pressed() const
    {
        const RetailFxRef character = g.menu.menuHost().menuFXStack().renderFX.controllers[0].pressed;
        return character;
    }
    // The menu stands still, with something to press.
    void settle()
    {
        std::string last;
        int same = 0;
        w.until("menu that stands still", 240, [&] {
            const std::string now = layout();
            same = !pressed() && !keys().fingerDown() && now == last && !keys().buttons().empty() ? same + 1 : 0;
            last = now;
            return same >= 4;
        });
    }
    void waitFor(const std::string& name)
    {
        w.until(("menu " + name + " (now " + page() + ")").c_str(), 240, [&] { return page() == name; });
        settle();
    }
    void showFocus()
    {
        if (keys().focus().empty()) use(Control::menuDown);
        if (keys().focus().empty()) w.fail(page() + ": a key shows no focus.");
    }
    // Over the arrows to a button; without a name, along every direction of every button. Returns the buttons.
    std::set<std::string> go(const std::string& target)
    {
        showFocus();
        std::set<std::string> seen, been, all;
        for (int moves = 0; moves < 300; ++moves) {
            // Turning a list's page changes the buttons, and with them the ways.
            seen.clear();
            std::string layout = page();
            for (const auto& button : keys().buttons()) {
                seen.insert(button.path);
                all.insert(button.path);
                layout += ' ' + button.path;
            }
            auto& known = ways[layout];
            const std::string here = keys().focus();
            been.insert(here);
            if (!target.empty() && (here == target || shortName(here) == target)) return {};
            if (target.empty() && std::includes(been.begin(), been.end(), seen.begin(), seen.end())) return all;
            const bool shown = std::any_of(seen.begin(), seen.end(), [&](const std::string& path) {
                return path == target || shortName(path) == target;
            });
            std::deque<std::pair<std::string, int>> queue{{here, -1}};
            std::set<std::string> passed{here};
            int next = -1;
            while (!queue.empty() && next < 0) {
                const auto [at, first] = queue.front();
                queue.pop_front();
                for (int side = 0; side < 4 && next < 0; ++side) {
                    // Left and right on an arrow turn a value or a page, which can take the target away.
                    const auto turns = [](const std::string& path) {
                        const auto name = shortName(path);
                        return name.find("Left") != std::string::npos || name.find("Right") != std::string::npos;
                    };
                    if (side >= 2 && shown && turns(at) && !turns(target)) continue;
                    const auto& to = known[at][size_t(side)];
                    const bool wanted = target.empty() ? !been.count(to) : to == target || shortName(to) == target;
                    if (to.empty() || (wanted && seen.count(to))) next = first < 0 ? side : first;
                    else if (passed.insert(to).second) queue.push_back({to, first < 0 ? side : first});
                }
            }
            if (next < 0) break;
            const auto top = page();
            use(std::array<Control, 4>{Control::menuUp, Control::menuDown, Control::menuLeft, Control::menuRight}[size_t(next)]);
            if (page() != top) w.fail(top + ": a direction left the menu for " + page() + '.');
            if (keys().fingerDown() || pressed()) settle(); // left and right turn a value
            known[here][size_t(next)] = keys().focus();
        }
        std::string missing;
        for (const auto& path : seen)
            if (!been.count(path)) missing += ' ' + path;
        for (const auto& [layout, known] : ways)
            if (layout.rfind(page() + ' ', 0) == 0)
                for (const auto& [from, to] : known)
                    std::cerr << "  " << from << ": up " << shortName(to[0]) << ", down " << shortName(to[1]) << ", left "
                              << shortName(to[2]) << ", right " << shortName(to[3]) << "\n";
        w.fail(page() + ": the directions do not reach " + (target.empty() ? "all of" + missing : target) + '.');
    }
    void press(const std::string& name)
    {
        go(name);
        const std::string path = keys().focus(), from = page();
        const void* character = nullptr;
        for (const auto& button : keys().buttons())
            if (button.path == path) character = button.character;
        hands.hold(Control::confirm, true);
        // Map's Legend and Objective have no press animation: they fold and unfold.
        const auto before = layout();
        bool took = false;
        for (int i = 0; i < 20 && !took; ++i) {
            w.run(1);
            // The button of the page that is up does nothing, for a finger either.
            const bool here = shortName(path) == "btnMenu" + std::to_string(place(from)[1]);
            took = pressed() == character || layout() != before || (here && keys().fingerDown());
        }
        hands.hold(Control::confirm, false);
        // A slider's press is its mute button's.
        if (!took && shortName(path) != "btnVolume") w.fail(from + ": the press did not reach " + path + '.');
        pressedButtons.insert(from + ' ' + path);
        w.run(1);
    }
    void back(const std::string& to)
    {
        const std::string from = page();
        settle();
        // On the map the original's Back key is the quit button; its Menu key goes back to the game.
        const Control way = from == "Map" ? Control::menu : Control::back;
        hands.hold(way, true);
        w.run(3);
        hands.hold(way, false);
        if (to.empty()) leave(from);
        else waitFor(to);
    }
    void leave(const std::string& from)
    {
        // The game can answer with a caption of its own: the confirm control closes it.
        for (int waited = 0; !(page().empty() && w.playable()); ++waited) {
            if (waited > 300) w.fail("no way out of " + from + " (" + w.state() + ").");
            const bool caption = from != page() && (page() == "Tutorial" || page() == "BlockingTutorial");
            if (caption && waited % 30 == 29) w.press(Control::confirm);
            else w.run(1);
        }
        w.run(5);
    }

    static constexpr std::array<std::array<const char*, 4>, 3> groups{{
        {"ServiceMissions", "ServiceWeaponShop", "ServiceCarRental", "ServiceCorruption"},
        {"OptionVolumes", "OptionControls", "OptionLanguage", "OptionGameSettings"},
        {"InfoAchievements", "InfoStatistics", "InfoHelp", "InfoAbout"}}};
    // The group of pages and the page button in it.
    static std::array<int, 2> place(const std::string& page)
    {
        for (int group = 0; group < 3; ++group)
            for (int tab = 0; tab < 4; ++tab)
                if (page == groups[size_t(group)][size_t(tab)]) return {group, tab};
        return {-1, -1};
    }
    // Every way into a menu that the game has here.
    void open(const std::string& name)
    {
        const auto goal = place(name);
        for (int moves = 0; moves < 12; ++moves) {
            const std::string at = page();
            if (at == name) return settle();
            const auto now = place(at);
            if (at == "Tutorial" || at == "BlockingTutorial") {
                settle();
                w.press(Control::confirm);
                w.run(30);
            } else if (at.empty()) {
                if (name == "InGameWeaponShop") g.session.applicationStates().pushWeaponShopMenu();
                else if (name == "InGameCarRental") g.session.applicationStates().pushCarRentalMenu();
                else if (name == "CopBribe") g.session.reviveHost().pushBustedMenu();
                else if (name == "CarRepair") {
                    g.menu.menuManager().repairCost = 50;
                    g.session.applicationStates().pushCarRepairMenu();
                } else {
                    use(Control::menu);
                    waitFor("Map");
                    continue;
                }
                waitFor(name);
            } else if (at == "Map" && goal[0] >= 0) {
                press("btnMenu" + std::to_string(goal[0]));
                waitFor(groups[size_t(goal[0])][0]);
            } else if (goal[0] >= 0 && now[0] == goal[0]) {
                press("btnMenu" + std::to_string(goal[1]));
                waitFor(name);
            } else {
                const bool inPause = now[0] >= 0;
                const Control way = at == "Map" ? Control::menu : Control::back;
                hands.hold(way, true);
                w.run(3);
                hands.hold(way, false);
                if (inPause) waitFor("Map");
                else if (at == "Confirm") {
                    w.until("way out of the question", 240, [&] { return page() != "Confirm"; });
                    settle();
                } else leave(at);
            }
        }
        w.fail("no way to " + name + " from " + page() + '.');
    }

    // The frame that the window shows, beside OPENGANGSTAR_FRAME_DUMP's own files (session_frame_renderer.cpp dumpMenuImage).
    void picture(const std::string& name) const
    {
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "OPENGANGSTAR_FRAME_DUMP") != 0 || !value) return;
        std::string folder = value;
        std::free(value);
        folder = folder.substr(0, folder.find('|'));
        std::filesystem::copy_file(folder + "/menu_session.bmp", folder + "/keys_" + hands.name() + "_" + name + ".bmp",
                                   std::filesystem::copy_options::overwrite_existing);
    }

    void reachAll(const std::string& name)
    {
        open(name);
        const auto all = go("");
        picture(name);
        reached[name] = int(all.size());
    }

    // A question starts on No, and both the press and Back answer No.
    void question(const std::string& from, const std::string& button, const std::string& name)
    {
        for (const bool byBack : {false, true}) {
            open(from);
            press(button);
            waitFor("Confirm");
            showFocus();
            if (shortName(keys().focus()) != "btnNo") w.fail(name + " does not start on No but on " + keys().focus() + '.');
            const auto all = go("");
            if (all.size() != 2) w.fail(name + " has " + std::to_string(all.size()) + " buttons.");
            picture(name);
            if (byBack) back(from);
            else {
                press("btnNo");
                waitFor(from);
            }
        }
        reached[name] = 2;
    }

    void pages()
    {
        const int cash = g.session.reviveHost().playerCash();
        g.session.reviveHost().setPlayerCash(100000);
        for (const char* name : {"Map", "ServiceMissions", "ServiceWeaponShop", "ServiceCarRental", "ServiceCorruption",
                                 "OptionVolumes", "OptionControls", "OptionLanguage", "OptionGameSettings", "InfoAchievements",
                                 "InfoStatistics", "InfoHelp", "InfoAbout"})
            reachAll(name);
        // A step down on a volume slider: the finger lands on it and goes past its end. Too low to hear.
        open("OptionVolumes");
        go("btnVolume");
        g.sound.setBusVolumes(0.03f, 0.03f);
        use(Control::menuLeft);
        w.run(6);
        auto& host = g.menu.menuHost();
        if (std::min(host.sfxVolume(), host.musicVolume()) != 0) w.fail("Left does not move the volume slider to its end.");
        g.sound.setBusVolumes(0, 0);
        // The shoulder buttons and Page Up / Down turn the pages.
        for (const char* name : {"OptionControls", "OptionLanguage", "OptionGameSettings", "OptionVolumes"}) {
            use(Control::nextPage);
            waitFor(name);
        }
        use(Control::previousPage);
        waitFor("OptionGameSettings");
        // A mouse button takes the focus away, a key brings it back to the same place.
        showFocus();
        const std::string place = keys().focus();
        g.touch.message(g.window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 2));
        w.run(3);
        if (!keys().focus().empty()) w.fail("the focus stays in the picture with the mouse.");
        g.touch.message(g.window, WM_LBUTTONUP, 0, MAKELPARAM(2, 2));
        w.run(2);
        use(Control::menuUp);
        if (keys().focus() != place) w.fail("the focus came back at " + keys().focus() + ", not at " + place + '.');
        // A click that begins and ends between two frames.
        g.touch.message(g.window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 2));
        g.touch.message(g.window, WM_LBUTTONUP, 0, MAKELPARAM(2, 2));
        w.run(3);
        if (!keys().focus().empty()) w.fail("the focus stays in the picture after a quick click.");
        question("Map", "btnMenu3", "Quit");
        question("ServiceWeaponShop", "btnItem0", "ServiceWeaponShopBuy");
        back("Map");
        back("");
        reachAll("InGameWeaponShop");
        question("InGameWeaponShop", "btnItem0", "InGameWeaponShopBuy");
        back("");
        reachAll("InGameCarRental");
        question("InGameCarRental", "btnItem0", "InGameCarRentalBuy");
        back("");
        for (const char* name : {"CarRepair", "CopBribe"}) {
            reachAll(name);
            back("");
            open(name);
            showFocus();
            if (shortName(keys().focus()) != "btnNo") w.fail(std::string(name) + " does not start on No.");
            press("btnNo");
            leave(name);
        }
        captions();
        corruption();
        failure();
        g.session.reviveHost().setPlayerCash(cash);
        std::string text;
        for (const auto& [name, count] : reached) text += (text.empty() ? "" : ", ") + name + ' ' + std::to_string(count);
        w.say("reached the buttons of " + text);
    }

    // The wanted level bought away: btnCorrupt is there only with one.
    void corruption()
    {
        auto& host = g.menu.menuHost();
        host.setWantedLevel(2);
        open("ServiceCorruption");
        const int cash = g.session.reviveHost().playerCash(), wanted = host.wantedLevel();
        press("btnCorrupt");
        w.run(20);
        if (host.wantedLevel() >= wanted || g.session.reviveHost().playerCash() >= cash)
            w.fail("btnCorrupt left the wanted level at " + std::to_string(host.wantedLevel()) + '.');
        host.setWantedLevel(0);
        open("Map");
        back("");
    }

    // The failure screen has no button: it waits for a press of the screen.
    void failure(const std::function<void()>& shown = {})
    {
        w.player().damageDisabled = false;
        w.player().setHealth(0);
        w.until("failure screen", 600, [&] { return w.top(kindFailure); });
        w.run(150);
        if (shown) shown();
        if (!w.top(kindFailure)) w.fail("the failure screen went without a press.");
        picture("Failure");
        int presses = 0;
        for (; w.top(kindFailure); ++presses) {
            if (presses == 10) w.fail("the failure screen does not close (" + w.state() + ").");
            w.press(Control::confirm);
            w.run(24);
        }
        // The player gets up and the script talks before the game goes on.
        for (int waited = 0, steady = 0; steady < 100; ++waited) {
            if (waited > 3000) w.fail("no way back from the failure screen (" + w.state() + ").");
            steady = w.playable() ? steady + 1 : 0;
            if (steady || waited % 30) w.run(1);
            else w.press(g.session.scriptManagerHost().skipButton().isVisible() ? Control::back : Control::confirm);
        }
        w.player().damageDisabled = true;
        w.say("left the failure screen with press " + std::to_string(presses));
    }

    // The dialogs over the game: their one button is the confirm control's.
    void captions()
    {
        g.session.tutorial().setTutorialIds(12422, 12423);
        g.session.tutorial().pushBlockingTutorial();
        w.until("blocking tutorial", 60, [&] { return w.top(kindBlockingTutorial) && page() == "BlockingTutorial"; });
        settle();
        w.press(Control::confirm);
        leave("BlockingTutorial");
        g.menu.menuManager().setTutorialIds(12422, 12423);
        g.menu.menuManager().push("Tutorial", true);
        settle();
        w.press(Control::confirm);
        leave("Tutorial");
        reached["BlockingTutorial"] = reached["Tutorial"] = 1;
    }

    // Presses every button of every menu; but the mission page's start, which the asset test presses.
    void everyButton()
    {
        g.session.reviveHost().setPlayerCash(1000000);
        for (const char* name : {"Map", "ServiceMissions", "ServiceWeaponShop", "ServiceCarRental", "ServiceCorruption",
                                 "OptionVolumes", "OptionControls", "OptionLanguage", "OptionGameSettings", "InfoAchievements",
                                 "InfoStatistics", "InfoHelp", "InfoAbout", "InGameWeaponShop", "InGameCarRental"}) {
            open(name);
            for (const auto& path : go("")) {
                const auto button = shortName(path);
                if (button == "btnStartMission") continue;
                open(name);
                bool there = false; // a press can take a button away (Map's Objective and Legend, a bought item)
                for (const auto& now : keys().buttons()) there = there || now.path == path;
                if (!there) {
                    gone.insert(std::string(name) + ' ' + path);
                    continue;
                }
                if (button == "btnMute") g.sound.setBusVolumes(0.01f, 0.01f); // something to mute, too low to hear
                press(path);
                w.run(12);
                g.sound.setBusVolumes(0, 0);
                if (page() == "Confirm") settle();
                else if (page().empty()) leave(name);
            }
            if (page() == "InGameWeaponShop" || page() == "InGameCarRental") back("");
        }
        // Yes, where the run goes on after it.
        open("InGameWeaponShop");
        press("btnItem0");
        waitFor("Confirm");
        press("btnYes");
        waitFor("InGameWeaponShop");
        back("");
        for (const char* name : {"CarRepair", "CopBribe"}) {
            open(name);
            press("btnYes");
            leave(name);
        }
        open("InfoHelp");
        press("btnMenu4");
        waitFor("Confirm");
        press("btnYes");
        w.until("browser request", 60, [&] { return browsers > 0; });
        browsers = 0;
        settle();
        open("Map");
        back("");
        w.say("pressed " + std::to_string(pressedButtons.size()) + " different buttons");
        for (const auto& path : pressedButtons) std::cout << "  " << hands.name() << " pressed " << path << "\n";
        for (const auto& path : gone) std::cout << "  " << hands.name() << " found no more " << path << "\n";
        std::cout << std::flush;
    }

    // Leaves the quit question open with Yes in focus: the caller's press ends the session.
    void askToQuit()
    {
        open("Map");
        press("btnMenu3");
        waitFor("Confirm");
        go("btnYes");
    }
    int browsers = 0;

private:
    const SessionInputSmoke& g;
    Hands& hands;
    Walkthrough& w;
    std::map<std::string, std::map<std::string, std::array<std::string, 4>>> ways;
    std::map<std::string, int> reached;
    std::set<std::string> pressedButtons, gone;
};

// After everything in a soak was let go, in a menu or in the game: its own keys are up, and no finger stays or comes down
// again (OG-719: a finger that scrolls a caption for a held key lifts and lands, so one frame alone can miss it).
void requireNoFinger(const SessionInputSmoke& game, const Keys& keys, Walkthrough& helper)
{
    if (!keys.sent.empty()) helper.fail("the soak itself still holds key " + std::to_string(*keys.sent.begin()) + ".");
    helper.run(20);
    for (int frame = 0; frame < 20; ++frame) {
        helper.run(1);
        if (game.touch.getTouchIDList().count != 0) helper.fail("a finger stayed on the screen with nothing held.");
    }
}
} // namespace

void runSessionMenuSmoke(const SessionInputSmoke& game, bool everyButton)
{
    game.sound.setBusVolumes(0, 0);
    Keys keys(game);
    Pad pad(game);
    Walkthrough byKeys(game, keys), byPad(game, pad);
    MenuHands keyMenus(game, keys, byKeys), padMenus(game, pad, byPad);
    game.menu.bindBrowser([&](const char*) { ++keyMenus.browsers; ++padMenus.browsers; }); // no smoke opens a browser
    byKeys.opening();
    byKeys.player().damageDisabled = true;
    keyMenus.pages();
    padMenus.pages();
    if (everyButton) {
        keyMenus.everyButton();
        padMenus.everyButton();
    }
    padMenus.askToQuit();
    game.menu.bindBrowser({});
}

void runSessionPauseSmoke(const SessionInputSmoke& game, const LoseFocus& away)
{
    game.sound.setBusVolumes(0, 0);
    Keys keys(game);
    Walkthrough w(game, keys);
    MenuHands menus(game, keys, w);
    w.opening([&] {
        if (!game.session.host().inCinematic()) w.fail("the skip button is up without a cinematic.");
        away("a cinematic", AfterPause::same);
    });
    w.player().damageDisabled = true;
    // The menu that came with the return, and back to the game.
    const auto closePause = [&] {
        menus.waitFor("Map");
        menus.back("");
    };
    for (int loss = 0; loss < 6; ++loss) { // every kind of loss
        away("the game on foot", AfterPause::pauseMenu);
        closePause();
    }
    keys.hold(Control::forward, true);
    w.run(10);
    away("the game with a key held", AfterPause::pauseMenu);
    closePause();
    w.standing("after the return, with the key still down");
    keys.hold(Control::forward, false);
    // The menu that opens is not opened twice.
    for (const int frames : {0, 1, 5}) {
        away("the game on foot", AfterPause::pauseMenu);
        w.run(frames);
        away("the pause menu " + std::to_string(frames) + " frames after its push", AfterPause::same);
        closePause();
    }
    for (const char* page : {"Map", "OptionVolumes", "InfoHelp", "ServiceWeaponShop"}) {
        menus.open(page);
        away(std::string("the pause menu's page ") + page, AfterPause::map);
        menus.waitFor("Map");
    }
    menus.press("btnMenu3");
    menus.waitFor("Confirm");
    away("the quit question", AfterPause::map);
    menus.waitFor("Map");
    menus.back("");
    const int cash = game.session.reviveHost().playerCash();
    game.session.reviveHost().setPlayerCash(100000);
    for (const char* menu : {"InGameWeaponShop", "InGameCarRental", "CarRepair", "CopBribe"}) {
        menus.open(menu);
        away(menu, AfterPause::same);
        menus.waitFor(menu);
        menus.back("");
    }
    game.session.reviveHost().setPlayerCash(cash);
    game.session.tutorial().setTutorialIds(12422, 12423);
    game.session.tutorial().pushBlockingTutorial();
    w.until("blocking tutorial", 60, [&] { return w.top(kindBlockingTutorial) && menus.page() == "BlockingTutorial"; });
    menus.settle();
    away("a blocking tutorial", AfterPause::same);
    menus.waitFor("BlockingTutorial");
    w.press(Control::confirm);
    menus.leave("BlockingTutorial");
    game.menu.menuManager().setTutorialIds(12422, 12423);
    game.menu.menuManager().push("Tutorial", true);
    menus.settle();
    away("a caption over the game", AfterPause::pauseMenu); // the Map comes over the caption
    menus.waitFor("Map");
    menus.back("Tutorial");
    w.until("the game under the caption", 60, [&] { return w.top(kindGameplay); });
    w.press(Control::confirm);
    menus.leave("Tutorial");
    // OG-750: the player closes the caption with the first click after the return, before the Map comes. The pause must stay,
    // and one way back must lead out of it.
    game.menu.menuManager().setTutorialIds(12422, 12423);
    game.menu.menuManager().push("Tutorial", true);
    menus.settle();
    const auto close = game.menu.centreOf("btnClose");
    if (!close) w.fail("the caption has no close button.");
    away("a caption that is closed after the return", AfterPause::pauseMenu);
    auto& pages = game.menu.menuHost();
    const auto click = game.touch.clientPoint(short(close->first), short(close->second), RECT{0, 0, 854, 480});
    game.touch.message(game.window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(click.x, click.y));
    w.run(1);
    game.touch.message(game.window, WM_LBUTTONUP, 0, MAKELPARAM(click.x, click.y));
    bool closed = false;
    for (int waited = 0; pages.depth() == 0 || pages.currentStateName() != "Map"; ++waited) {
        if (waited == 30) w.fail("no Map after the return (" + w.state() + ").");
        closed |= pages.depth() == 0;
        w.run(1);
    }
    if (!closed) w.fail("the caption was not closed before the Map came.");
    w.run(30);
    if (!w.top(kindInGameMenu) || pages.depth() != 1) w.fail("the Map is open over the running game (" + w.state() + ").");
    closePause();
    menus.failure([&] { away("the failure screen", AfterPause::same); });
    w.takeCar();
    keys.hold(Control::gas, true);
    w.run(30);
    away("the game in a car", AfterPause::pauseMenu);
    closePause();
    keys.hold(Control::gas, false);
    if (!w.seated()) w.fail("the player lost the car in the pause.");
}

// The quit question over the pause menu's Map. Its Yes ends the session, which is no part of a soak.
static bool quitQuestion(const SessionInputSmoke& game)
{
    const auto& stack = game.menu.menuHost().menuFXStack().stack;
    return stack.size() >= 2 && stack.back()->name == "Confirm" && stack[stack.size() - 2]->name == "Map";
}

// OG-750: the pause menu's Map is up while the game under it runs: no key leads out of that.
static bool mapWithoutPause(const SessionInputSmoke& game)
{
    StateBase* const top = retailStateMachineTop(game.states);
    if (!top || top->isKindOf(kindInGameMenu)) return false;
    for (const auto& page : game.menu.menuHost().menuFXStack().stack)
        if (page->name == "Map") return true;
    return false;
}

void runSessionMenuSoak(const SessionInputSmoke& game, uint32_t seed, uint32_t frames)
{
    game.sound.setBusVolumes(0, 0);
    Keys keys(game);
    Pad pad(game);
    Walkthrough helper(game, keys);
    int browsers = 0;
    game.menu.bindBrowser([&](const char*) { ++browsers; });
    std::minstd_rand random(seed + 1);
    const auto roll = [&](int n) { return static_cast<int>(random() % static_cast<uint32_t>(n)); };
    constexpr std::array<WPARAM, 18> codes{VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_SPACE, VK_PRIOR, VK_NEXT, 'W', 'A',
                                           'S', 'D', VK_OEM_PLUS, VK_OEM_MINUS, VK_ESCAPE, VK_APPS, VK_RETURN, 'E'};
    std::array<bool, 256> down{};
    std::map<std::string, int> counts;
    std::array<int, 2> pointer{400, 240};
    bool mouse = false;
    std::string last = "start";
    uint32_t frame = 0;
    const auto name = [&] {
        auto& host = game.menu.menuHost();
        return host.depth() > 0 ? host.currentStateName() : std::string();
    };
    const auto letGo = [&] {
        for (size_t code = 0; code < down.size(); ++code)
            if (std::exchange(down[code], false)) keys.key(code, false);
        pad.state = {};
        pad.apply();
        if (std::exchange(mouse, false)) game.touch.message(game.window, WM_LBUTTONUP, 0, MAKELPARAM(pointer[0], pointer[1]));
    };
    const auto quitting = [&] { return quitQuestion(game); };
    // Out of whatever is open, by the back and confirm controls alone.
    const auto comeBack = [&] {
        letGo();
        for (int tries = 0; !helper.playable(); ++tries) {
            if (tries > 200) helper.fail("no way back from " + name() + " (" + helper.state() + ").");
            const bool confirms = helper.top(kindGameplay) || helper.top(kindBlockingTutorial) || helper.top(kindFailure);
            helper.press(name() == "Map" ? Control::menu
                         : confirms && !game.session.scriptManagerHost().skipButton().isVisible() ? Control::confirm
                                                                                                  : Control::back);
            helper.run(24);
            frame += 30;
        }
        ++counts["came back by keys"];
    };
    helper.opening();
    helper.player().damageDisabled = true;
    try {
        int stay = 0;
        while (frame < frames) {
            if (helper.playable() && !helper.seated() && helper.player().carState().carState == 0) {
                game.session.reviveHost().setPlayerCash(100000);
                if (roll(2)) { // held while the menu opens
                    const auto code = codes[size_t(roll(14))];
                    down[code] = true; // OG-719: letGo lets it go too
                    keys.key(code, true);
                }
                switch (roll(7)) {
                case 0: game.session.applicationStates().pushWeaponShopMenu(); break;
                case 1: game.session.applicationStates().pushCarRentalMenu(); break;
                case 2: game.session.reviveHost().pushBustedMenu(); break;
                case 3:
                    game.menu.menuManager().repairCost = 50;
                    game.session.applicationStates().pushCarRepairMenu();
                    break;
                case 4:
                    game.menu.menuManager().setTutorialIds(12422, 12423);
                    game.menu.menuManager().push("Tutorial", true);
                    if (roll(2)) helper.press(Control::back);
                    break;
                default: helper.press(roll(2) ? Control::back : Control::menu); break;
                }
                stay = 200 + roll(600);
                ++counts["opened " + (name().empty() ? "a pause" : name())];
            }
            for (; stay > 0 && frame < frames; --stay, ++frame) {
                if (name().empty() && roll(20) == 0) break;
                if (mapWithoutPause(game)) helper.fail("the Map is open over the running game (" + helper.state() + ").");
                const bool ask = quitting();
                if (ask) {
                    // Accept only while No has the focus.
                    keys.key(VK_RETURN, false);
                    keys.key(VK_SPACE, false);
                    down[VK_RETURN] = down[VK_SPACE] = false;
                    pad.state.wButtons &= WORD(~XINPUT_GAMEPAD_A);
                    pad.apply();
                    // A finger that was down before the question and lifts over Yes presses it, as in the original.
                    if (mouse && pointer != std::array<int, 2>{2, 2}) {
                        pointer = {2, 2};
                        game.touch.message(game.window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(2, 2));
                    }
                }
                if (roll(3) == 0) {
                    const auto code = codes[size_t(roll(int(codes.size())))];
                    const bool accept = code == VK_RETURN || code == VK_SPACE;
                    if ((!ask || !accept) && ((code != VK_ESCAPE && code != VK_APPS) || down[code] || roll(6) == 0)) {
                        down[code] = !down[code];
                        keys.key(code, down[code]);
                        last = (down[code] ? "key down " : "key up ") + std::to_string(code) + " in " + name();
                    }
                }
                if (roll(4) == 0) {
                    const auto stick = [&] { return SHORT(roll(3) == 0 ? 0 : roll(65535) - 32767); };
                    switch (roll(6)) {
                    case 0: pad.state.sThumbLX = stick(); pad.state.sThumbLY = stick(); break;
                    case 1: pad.state.sThumbRX = stick(); pad.state.sThumbRY = stick(); break;
                    case 2: pad.state.bLeftTrigger = BYTE(roll(2) * 255); break;
                    case 3: pad.state.bRightTrigger = BYTE(roll(2) * 255); break;
                    default: {
                        const WORD button = WORD(1u << roll(16));
                        const bool leaves = button == XINPUT_GAMEPAD_B || button == XINPUT_GAMEPAD_START;
                        if ((!ask || button != XINPUT_GAMEPAD_A) && (!leaves || (pad.state.wButtons & button) || roll(6) == 0))
                            pad.state.wButtons ^= button;
                    }
                    }
                    pad.apply();
                    last = "pad in " + name();
                }
                if (roll(300) == 0) { // unplugged
                    pad.state = {};
                    pad.apply();
                    ++counts["pad unplugged"];
                }
                if (roll(300) == 0) {
                    keys.focusLost();
                    down = {};
                    mouse = false;
                    ++counts["focus lost"];
                }
                if (mouse ? roll(6) == 0 : !ask && roll(60) == 0) {
                    if (!mouse) pointer = {roll(854), roll(480)};
                    mouse = !mouse;
                    game.touch.message(game.window, mouse ? WM_LBUTTONDOWN : WM_LBUTTONUP, mouse ? MK_LBUTTON : 0,
                                       MAKELPARAM(pointer[0], pointer[1]));
                    last = "mouse in " + name();
                }
                const auto before = name();
                game.step();
                if (name() != before) ++counts["to " + (name().empty() ? "the game" : name())];
                if (game.touch.pointerDown() && !game.menu.keys().focus().empty()) helper.fail("a focus under the mouse.");
            }
            letGo();
            requireNoFinger(game, keys, helper); // in the menu that is still open
            frame += 40;
            comeBack();
        }
        letGo();
        requireNoFinger(game, keys, helper);
    } catch (const std::exception& error) {
        throw std::runtime_error("OG-705 soak, seed " + std::to_string(seed) + ", frame " + std::to_string(frame) + ", after " +
                                 last + ": " + error.what());
    }
    game.menu.bindBrowser({});
    std::cout << "OG-705 soak: seed " << seed << ", " << frame << " frames, browser requests " << browsers;
    for (const auto& [what, count] : counts) std::cout << ", " << what << ' ' << count;
    std::cout << ".\n" << std::flush;
}

void runSessionInputSmoke(const SessionInputSmoke& game)
{
    game.sound.setBusVolumes(0, 0);
    Keys keys(game);
    Pad pad(game);
    Walkthrough byKeys(game, keys), byPad(game, pad);
    byKeys.opening();
    byKeys.all();
    byPad.all();
    std::cout << "Session keys smoke: the keyboard and the gamepad played the session.\n" << std::flush;
}

void runSessionInputSoak(const SessionInputSmoke& game, uint32_t seed, uint32_t frames)
{
    game.sound.setBusVolumes(0, 0);
    Keys keys(game);
    Pad pad(game);
    Walkthrough helper(game, keys);
    std::minstd_rand random(seed + 1);
    const auto roll = [&](int n) { return static_cast<int>(random() % static_cast<uint32_t>(n)); };
    constexpr std::array<WPARAM, 21> codes{'W', 'A', 'S', 'D', VK_UP, VK_LEFT, VK_DOWN, VK_RIGHT, 'E', 'F', 'Q', 'R', 'X', VK_TAB,
                                           VK_ESCAPE, VK_APPS, VK_RETURN, VK_SPACE, VK_OEM_4, VK_OEM_6, 'W'};
    constexpr std::array<WORD, 14> buttons{
        XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK,
        XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
        XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT};
    std::array<bool, 256> down{};
    std::map<std::string, int> counts;
    std::array<bool, 2> mouse{};
    std::array<int, 2> pointer{400, 240};
    int away = 0;
    const auto click = [&](size_t button, bool press) {
        mouse[button] = press;
        const WPARAM held = (mouse[0] ? MK_LBUTTON : 0) | (mouse[1] ? MK_RBUTTON : 0);
        const UINT type = button == 0 ? (press ? WM_LBUTTONDOWN : WM_LBUTTONUP) : (press ? WM_RBUTTONDOWN : WM_RBUTTONUP);
        game.touch.message(game.window, type, held, MAKELPARAM(pointer[0], pointer[1]));
    };
    const auto letGo = [&] {
        for (size_t code = 0; code < down.size(); ++code)
            if (std::exchange(down[code], false)) keys.key(code, false);
        pad.state = {};
        pad.apply();
        for (size_t button = 0; button < 2; ++button)
            if (mouse[button]) click(button, false);
    };
    std::string last = "start";
    uint32_t frame = 0;
    try {
        for (; frame < frames; ++frame) {
            if (mapWithoutPause(game)) helper.fail("the Map is open over the running game (" + helper.state() + ").");
            const bool gameplay = helper.top(kindGameplay);
            const bool ask = quitQuestion(game); // its confirm keys and button are let go, and not pressed
            if (ask) {
                for (const WPARAM code : {WPARAM(VK_RETURN), WPARAM(VK_SPACE)})
                    if (std::exchange(down[code], false)) keys.key(code, false);
                if (pad.state.wButtons & XINPUT_GAMEPAD_A) {
                    pad.state.wButtons &= WORD(~XINPUT_GAMEPAD_A);
                    pad.apply();
                }
                ++counts["frames in the quit question"];
            }
            if (roll(4) == 0) {
                const auto code = codes[size_t(roll(int(codes.size())))];
                const bool menuKey = code == VK_ESCAPE || code == VK_APPS;
                if (ask && (code == VK_RETURN || code == VK_SPACE)) {
                } else if (!menuKey || down[code] || roll(12) == 0) {
                    down[code] = !down[code];
                    keys.key(code, down[code]);
                    last = (down[code] ? "key down " : "key up ") + std::to_string(code);
                }
            }
            for (size_t code = 0; code < down.size(); ++code)
                if (down[code] && roll(3) == 0) keys.key(code, true); // Windows' key repeat
            if (roll(5) == 0) {
                const auto stick = [&] { return SHORT(roll(3) == 0 ? 0 : roll(65535) - 32767); };
                switch (roll(6)) {
                case 0: pad.state.sThumbLX = stick(); pad.state.sThumbLY = stick(); break;
                case 1: pad.state.sThumbRX = stick(); pad.state.sThumbRY = stick(); break;
                case 2: pad.state.bLeftTrigger = BYTE(roll(2) * roll(256)); break;
                case 3: pad.state.bRightTrigger = BYTE(roll(2) * roll(256)); break;
                default: {
                    const WORD button = buttons[size_t(roll(int(buttons.size())))];
                    const bool menuButton = button == XINPUT_GAMEPAD_B || button == XINPUT_GAMEPAD_START;
                    if (ask && button == XINPUT_GAMEPAD_A) break;
                    if (!menuButton || (pad.state.wButtons & button) || roll(12) == 0) pad.state.wButtons ^= button;
                }
                }
                pad.apply();
                last = "pad";
            }
            if (roll(400) == 0) { // the gamepad is unplugged
                pad.state = {};
                pad.apply();
            }
            if (roll(300) == 0) {
                keys.focusLost();
                down = {};
                mouse = {};
                ++counts["focus lost"];
                last = "focus lost";
            }
            if (gameplay && roll(25) == 0) {
                const size_t button = size_t(roll(2));
                click(button, !mouse[button]);
                last = "mouse";
            }
            if (mouse[0] || mouse[1]) {
                pointer = {std::clamp(pointer[0] + roll(61) - 30, 0, 853), std::clamp(pointer[1] + roll(61) - 30, 0, 479)};
                // A finger that was down before the question and lifts over Yes presses it, as in the original.
                if (ask) pointer = {2, 2};
                game.touch.message(game.window, WM_MOUSEMOVE, (mouse[0] ? MK_LBUTTON : 0) | (mouse[1] ? MK_RBUTTON : 0),
                                   MAKELPARAM(pointer[0], pointer[1]));
            } else {
                pointer = {roll(854), roll(480)};
            }
            // A helping hand, so that the random input reaches cars, guns and sights.
            if (helper.playable() && !helper.seated() && helper.player().carState().carState == 0 && roll(250) == 0) {
                if (auto* const car = roll(2) == 0 ? helper.nearestCar() : nullptr) {
                    const auto door = car->pooledScene().leftDoor->absolute();
                    const auto right = car->getRight();
                    helper.player().setPosition({door[12] + 75.f * right[0], door[13] + 75.f * right[1], door[14] + 75.f * right[2]});
                    ++counts["put beside a car"];
                } else {
                    const int32_t type = 1 + roll(9);
                    helper.weapons().unlockWeapon(type);
                    if (const auto ammo = helper.weapons().getWeaponInList(type)->ammoType(); ammo >= 0 && ammo != 6)
                        helper.weapons().setAmmo(ammo, 50);
                    game.session.playerWeaponHost().hudSwitchWeapon(type);
                    game.session.playerWeaponHost().characterSwitchWeapon();
                    ++counts["given a weapon"];
                }
                last = "help";
            }
            game.step();
            if (helper.playable()) {
                away = 0;
                ++counts[helper.seated()                                               ? "frames driving"
                         : game.hud.activeHud() == RetailHud::ActiveHud::walking ? "frames on foot"
                                                                                  : "frames in a sight"];
                continue;
            }
            // A menu, a caption or a failure that the random input does not leave: the buttons a player would touch.
            if (++away < 90 || away % 45 != 0) continue;
            ++counts[helper.top(kindInGameMenu) ? "left the menu by touch" : helper.top(kindFailure) ? "failure" : "other wait"];
            letGo();
            helper.run(4);
            frame += 4;
            for (const char* button : {"btnNo", "btnClose", "btnBack"})
                // A page that slides in has its buttons outside the screen, where no mouse reaches them.
                if (const auto centre = game.menu.centreOf(button); centre && centre->first >= 0 && centre->second >= 0) {
                    helper.tap(button);
                    frame += 4;
                    break;
                }
        }
        letGo();
        requireNoFinger(game, keys, helper);
        // Behind a sight that a mouse click opened in the middle of a walk, the walk mode stays until the sight is left, as in
        // the original (CONTROLS.md, "The sight").
        if (helper.playable() && !helper.seated() && game.hud.activeHud() == RetailHud::ActiveHud::walking)
            helper.standing("with nothing held");
        if (away > 3000) helper.fail("the soak did not come back to the game for " + std::to_string(away) + " frames.");
    } catch (const std::exception& error) {
        throw std::runtime_error("OG-677 soak, seed " + std::to_string(seed) + ", frame " + std::to_string(frame) + ", after " +
                                 last + ": " + error.what());
    }
    std::cout << "OG-677 soak: seed " << seed << ", " << frame << " frames";
    for (const auto& [name, count] : counts) std::cout << ", " << name << ' ' << count;
    std::cout << ".\n" << std::flush;
}
