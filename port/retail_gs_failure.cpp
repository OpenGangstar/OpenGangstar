#include "retail_gs_failure.h"

#include "world_host_script_game.h" // RetailFailureCutsceneStatics

#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {
// __aeabi_d2iz: truncation toward zero, saturating; NaN gives 0.
std::int32_t d2iz(double value) {
    if (std::isnan(value))
        return 0;
    if (value >= 2147483647.0)
        return std::numeric_limits<std::int32_t>::max();
    if (value <= -2147483648.0)
        return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value);
}

// GSFailure::update 0x2e2128..0x2e2142 / draw2d: the Mission::failureCause text ids.
constexpr std::int32_t deathCaption = 0x305a;   // failureCause bit 2
constexpr std::int32_t arrestCaption = 0x305d;  // failureCause bit 1
constexpr std::int32_t missionCaption = 0x304d; // otherwise, with Mission::failureCause in slot 5
constexpr std::int32_t pressPrompt = 0x5001;    // slot 6 while +8 < 0 and +8 bit 9 is set
} // namespace

RetailGSFailure::RetailGSFailure(RetailGSFailureHost &h, std::function<void()> released)
    : host(h), releasedCallback(std::move(released)) {}

RetailGSFailure::~RetailGSFailure() {
    if (releasedCallback)
        releasedCallback();
}

void RetailGSFailure::ctor(const StateMachine *) {
    enteredFlag = true;
    host.clearTouchScreen();
    host.hideHud();
    host.pauseScripts();
    host.createAnimation(); // 0x2e1ff4: operator new(0x2c), AnimObject() 0x349375, +4 = it
    animation = true;
    host.setAnimationSprite();
    host.setAnimationPosition(0.0f, 0.0f, 0.0f); // .word 0 in r1 / r2 / r3
    host.setAnimation(4, 0);
    host.setCameraTouchScreenInputs(false);
    timerMs = 1000; // 0x2e2030: 0xfa << 2
    if (host.missionState() == 5)
        host.missionIdle();
    else
        host.missionFail();
    host.beginCutsceneSound();
    if (host.playerDead()) {
        host.stopSound(0x77, -1, 0);
        host.setAnimation(4, 0);
        host.playPriorityAudio(0x12, false);
    } else if (host.playerArrested()) {
        host.stopSound(0x77, -1, 0);
        host.setAnimation(6, 0);
        host.playPriorityAudio(0x12, false);
    } else {
        host.setAnimation(5, 0);
        host.playPriorityAudio(0x16, false);
    }
}

void RetailGSFailure::dtor(const StateMachine *) {
    host.setText(4, -1);
    host.setText(5, -1);
    host.setText(6, -1);
    if (animation)
        host.deleteAnimation(); // +4 keeps its (dangling) value in the original; only ~GSFailure follows
    host.showHud();
    host.resumeScripts();
    host.unlockControls();
    host.stopPlayer();
}

void RetailGSFailure::update(StateMachine *sm) {
    // +8 = d2iz(i2d(+8) - timestamp) (__aeabi_i2d, __aeabi_dsub, __aeabi_d2iz).
    timerMs = d2iz(static_cast<double>(timerMs) - sm->getTimeStamp());
    if (!host.animationOver())
        host.updateAnimation(d2iz(sm->getTimeStamp())); // AnimObject vt+0
    if (timerMs > 0)
        return;
    host.setCameraTouchScreenInputs(true);
    if (!host.screenPressed())
        return;
    host.endCutsceneSound();
    // 0x2e2168: unless script 17 is in state 2, start the first failure cutscene not yet seen.
    // The flag of each cutscene is read before its Player test (isDead / +424 are not reached once seen).
    if (host.scriptState(0x11) != 2) {
        auto &seen = host.cutscenes();
        if (!seen.die && host.playerDead()) {
            host.startScript(0x5b); // the death cutscene
            seen.die = true;
        } else if (!seen.busted && host.playerArrested()) {
            host.startScript(0x5a); // the arrest cutscene
            seen.busted = true;
        } else if (!seen.missionFailed) {
            host.startScript(0x5c); // the mission failure cutscene
            seen.missionFailed = true;
        }
    }
    // 0x2e21a4: a death or an arrest respawns the Player.
    if (host.playerDead() || host.playerArrested()) {
        if (host.playerArrested())
            host.recordNbArrests();
        if (!host.achievementCompleted(3) || host.achievementCompleted(4))
            host.respawnFromBustedOrDie(host.playerArrested());
        host.minimapFollowPlayer();
        host.respawnPlayer();
        for (auto *object = host.firstGameObject(); object;) {
            auto *next = host.nextGameObject(*object); // +0xc, read before the despawn
            if (host.gameObjectFlags(*object) & 0x80u)
                host.despawn(*object);
            object = next;
        }
    }
    // 0x2e21c4: flags240 bit 10 (0x400) with a vehicle: the vehicle camera; else the Player camera.
    if ((host.playerFlags240() & 0x400u) && host.playerHasVehicle())
        host.cameraFollowVehicle();
    else
        host.cameraFollowPlayer();
    host.popApplicationState(); // deletes this state; nothing of it is read after the call
}

std::int32_t RetailGSFailure::overlayAlpha(std::int32_t timer) {
    if (timer <= 0)
        return 0x80;
    // 0x80 - (timer << 7) / 1000 (lsls #7, __aeabi_idiv): the shift wraps in 32 bits.
    const auto scaled = static_cast<std::int32_t>(static_cast<std::uint32_t>(timer) << 7);
    return static_cast<std::int32_t>(0x80u - static_cast<std::uint32_t>(scaled / 1000));
}

std::uint32_t RetailGSFailure::overlayColor(std::int32_t alpha, bool causeBit1) {
    // SColor bytes (blue, green, red, alpha): strb 0 / 0xff at +0, 0 at +1, 0xff / 0 at +2, alpha at +3.
    return (static_cast<std::uint32_t>(alpha) & 0xffu) << 24 | (causeBit1 ? 0x00ff0000u : 0x000000ffu);
}

void RetailGSFailure::draw2d(const StateMachine *) {
    const auto size = host.screenDimensions();
    host.bindVideoDriver();
    if (host.failureCause() & 6) {
        const auto alpha = overlayAlpha(timerMs);
        if (alpha > 0) {
            const bool causeBit1 = (host.failureCause() & 2) != 0;
            host.drawRectangle(overlayColor(alpha, causeBit1), size[0], size[1]);
        }
    }
    if (!animation)
        throw std::logic_error("GSFailure::draw2d 0x2e1e9a: AnimObject::Draw 0x34950d of a NULL +4 (before "
                               "GSFailure::ctor; the original dereferences NULL).");
    host.drawAnimation();
    if (!host.animationOver())
        return;
    std::int32_t caption;
    std::int32_t detail = -1;
    if (host.failureCause() & 4) {
        caption = deathCaption;
    } else if (host.failureCause() & 2) {
        caption = arrestCaption;
    } else {
        detail = host.missionFailureCause();
        caption = missionCaption;
    }
    host.setText(4, caption);
    host.setText(5, detail);
    host.setText(6, timerMs < 0 && (static_cast<std::uint32_t>(timerMs) & 0x200u) ? pressPrompt : -1);
}

RetailGSFailure &retailPushGSFailure(StateMachine &machine, RetailGSFailureHost &host, std::function<void()> released,
                                     const std::function<void(RetailGSFailure &)> &created) {
    auto *state = new RetailGSFailure(host, std::move(released));
    try {
        if (created)
            created(*state);
        machine._pushState(state);
    } catch (...) {
        if (!state->entered())
            delete state; // not pushed: the pause of the state below threw
        throw;
    }
    return *state;
}
