#pragma once

#include "StateMachine.h"
#include "application_input_smoke.h"
#include "retail_application.h"
#include "retail_player_object.h"
#include "win32_touch.h"
#include "world_session.h"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

// The player on the street, by the game's own controls.
class SessionStreet {
public:
    SessionStreet(const SessionInputSmoke& game, std::string name) : g(game), name(std::move(name)) {}
    [[noreturn]] void fail(const std::string& what) const { throw std::runtime_error(name + ": " + what + '.'); }
    void say(const std::string& what) const { std::cout << name << ": " << what << ".\n" << std::flush; }
    RetailPlayerObject& player() const { return *g.session.player(); }
    RetailWeaponManager& weapons() const { return *g.session.weaponManager(); }
    RetailGameObjectManagerLists& lists() const { return g.session.loader().manager()->lists(); }
    bool playable() const
    {
        StateBase* const state = retailStateMachineTop(g.states);
        return state && state->isKindOf(1 /* gameplay */) && g.hud.isVisible() && !g.hud.isLocked() &&
               !g.session.host().controlManager().isLocked() && !g.session.host().inCinematic();
    }
    void run(int count) const { for (int i = 0; i < count; ++i) g.step(); }
    void untilPlayable() const
    {
        for (int steady = 0, waited = 0; steady < 30; ++waited) {
            if (waited > 2000) fail("the game does not start");
            g.step();
            steady = playable() ? steady + 1 : 0;
        }
    }
    void equip(int32_t type) const
    {
        weapons().unlockWeapon(type);
        weapons().setAmmo(weapons().getWeaponInList(type)->ammoType(), 200);
        g.session.playerWeaponHost().hudSwitchWeapon(type);
        g.session.playerWeaponHost().characterSwitchWeapon();
        run(40);
    }
    void key(WPARAM code, bool down) const { g.touch.message(g.window, down ? WM_KEYDOWN : WM_KEYUP, code, 0); }
    void face(const std::array<float, 3>& at) const
    {
        player().turnToward(RetailActorHeadingPoint{at[0], at[1], at[2]});
        player().sceneNode()->root().updateAbsolutePosition(true);
    }

    const SessionInputSmoke& g;
    std::string name;
};
