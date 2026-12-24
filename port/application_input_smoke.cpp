#include "application_input_smoke.h"

#include "StateMachine.h"
#include "menu_runtime.h"
#include "retail_application.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_player_object.h"
#include "win32_touch.h"
#include "world_session.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr int kindGameplay = 1, kindBlockingTutorial = 2, kindFailure = 7, kindInGameMenu = 16;

enum class Control { forward, left, right, backward, gas, brake, car, attack, weapon, lock, back, menu, confirm, radio, station };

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
    void key(WPARAM code, bool down) { game.touch.message(game.window, down ? WM_KEYDOWN : WM_KEYUP, code, 0); }
    void hold(Control control, bool down) override
    {
        static const std::map<Control, WPARAM> codes{
            {Control::forward, 'W'}, {Control::left, 'A'}, {Control::right, 'D'}, {Control::backward, 'S'}, {Control::gas, 'W'},
            {Control::brake, 'S'}, {Control::car, 'E'}, {Control::attack, 'F'}, {Control::weapon, VK_TAB}, {Control::lock, 'Q'},
            {Control::back, VK_ESCAPE}, {Control::menu, VK_APPS}, {Control::confirm, VK_RETURN}, {Control::radio, 'R'},
            {Control::station, VK_OEM_6}};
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
            {Control::radio, WORD(XINPUT_GAMEPAD_DPAD_UP)}, {Control::station, WORD(XINPUT_GAMEPAD_DPAD_RIGHT)}};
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
               ", menu depth " + std::to_string(g.menu.menuHost().depth());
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
    void opening()
    {
        int skipped = 0, confirmed = 0, steady = 0;
        for (int waited = 0; steady < 30; ++waited) {
            if (waited > 6000) fail("the opening did not end.");
            if (g.session.scriptManagerHost().skipButton().isVisible()) {
                hands.hold(Control::back, true);
                run(3);
                hands.hold(Control::back, false);
                until("end of the skipped cinematic", 60, [&] { return !g.session.scriptManagerHost().skipButton().isVisible(); });
                if (top(kindInGameMenu)) fail("the skip also opened the pause menu.");
                ++skipped;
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

    void drive()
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
        fight();
        sight();
        drive();
    }

private:
    const SessionInputSmoke& g;
    Hands& hands;
    std::array<float, 3> home{};
};
} // namespace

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
            const bool gameplay = helper.top(kindGameplay);
            if (roll(4) == 0) {
                const auto code = codes[size_t(roll(int(codes.size())))];
                const bool menuKey = code == VK_ESCAPE || code == VK_APPS;
                if (!menuKey || down[code] || roll(12) == 0) {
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
                game.touch.message(game.window, WM_KILLFOCUS, 0, 0);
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
        helper.run(60);
        if (game.touch.getTouchIDList().count != 0) helper.fail("a finger stayed on the screen with nothing held.");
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
