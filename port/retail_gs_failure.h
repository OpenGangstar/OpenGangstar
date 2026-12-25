#pragma once

// OG-256: the GSFailure application state (app/GSFailure.cpp), the screen of a death, an arrest or a
// mission failure. ScriptManager::update's s_failure block pushes it (StateMachine::getInstance 0x2d44c5
// ->pushState<GSFailure> 0x33e775: operator new(0xc), GSFailure() 0x2e233d, _pushState 0x2d65dd).
//
// vtable for GSFailure 0x4a8ce0 (StateBase slots, STATE_MACHINE.md), every slot read from the ELF:
//   +0x00 ~GSFailure 0x2e24dd          +0x04 deleting ~GSFailure 0x2e24b1 (vtable stores only)
//   +0x08 ctor 0x2e1fd5                +0x0c dtor 0x2e1f65
//   +0x10 pause   StateBase 0x2daca1   +0x14 resume  StateBase 0x2daca5
//   +0x18 update 0x2e20dd              +0x1c draw    StateBase 0x2dacad
//   +0x20 draw2d 0x2e1e15              +0x24 sleep   StateBase 0x2dacb5
//   +0x28 wakeup  StateBase 0x2dacb9   +0x2c isDrawable StateBase 0x2dacbd (true)
//   +0x30 isKindOf 0x2e1dd5 (kind == 7)
// GSFailure is not an IEventReceiver (no onEvent).
//
// 12 bytes: vtable, +4 AnimObject* (the failure caption animation over the ScriptManager cinematics
// HUD sprite), +8 int timer (ms; the input lock of 1000 ms, then the blinking "press" prompt).
//
// Every callee outside GSFailure.cpp is a RetailGSFailureHost method named after its original call; the
// state holds only the original control flow. Verified by tests/retail_gs_failure.cpp against
// tests/retail_gs_failure_original.inc (unicorn over the original ELF).

#include "StateMachine.h"
#include "retail_hud.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>

class RetailLevelObject;
struct RetailFailureCutsceneStatics; // world_host_script_game.h: GSFailure::s_bCutscene* 0x4b6dbc..0x4b6dbe

// One driver draw of GSFailure::draw2d 0x2e1e15, in issue order, for the renderer that presents the 2D
// overlay (the original draws immediately through IVideoDriver / ASprite; RetailMissionOverlayDraw's pattern).
struct RetailGSFailureDraw {
    enum class Op : std::uint8_t {
        rectangle, // IVideoDriver vt+0xc8 draw2DRectangle(SColor(color), rect(0, 0, width, height), NULL)
        animation, // the +4 AnimObject::Draw 0x34950d: `commands` (ASprite::PaintAFrame of its +0x28 sprite)
    };
    Op op = Op::rectangle;
    std::uint32_t color = 0;
    std::int32_t width = 0, height = 0;
    RetailHudDrawList commands;
};

// The callees of GSFailure's state methods. Each names its original call; no defaults.
class RetailGSFailureHost {
  public:
    virtual ~RetailGSFailureHost() = default;
    // ---- shared by ctor / dtor
    virtual void clearTouchScreen() = 0;      // Application +0x2c TouchScreenBase::clear 0x34c399
    virtual void hideHud() = 0;               // Application +0x4c CHudManager::hide 0x323d69
    virtual void showHud() = 0;               // Application +0x4c CHudManager::show 0x3235b1
    virtual void pauseScripts() = 0;          // ScriptManager::getInstance 0x33d361 ->pause 0x33d105
    virtual void resumeScripts() = 0;         // ScriptManager::getInstance ->resume 0x33cffd
    // ---- the +4 AnimObject
    virtual void createAnimation() = 0;       // operator new(0x2c), AnimObject::AnimObject 0x349375
    virtual void setAnimationSprite() = 0;    // AnimObject +0x28 = ScriptManager::getCinematicsHudSprite 0x33d0a5
    virtual void setAnimationPosition(float x, float y, float z) = 0; // AnimObject::SetPosition 0x3493c1
    virtual void setAnimation(std::int32_t id, std::int32_t flags) = 0; // AnimObject::SetAnim(int, int) 0x349401
    virtual bool animationOver() = 0;         // AnimObject::IsAnimOver 0x349445
    virtual void updateAnimation(std::int32_t elapsed) = 0; // AnimObject vt+0 (AnimObject::Update 0x349639)
    virtual void drawAnimation() = 0;         // AnimObject::Draw 0x34950d
    virtual void deleteAnimation() = 0;       // ~AnimObject 0x3493a1, operator delete
    // ---- camera
    virtual void setCameraTouchScreenInputs(bool enabled) = 0; // CameraManager::getInstance 0x332539 ->setTouchScreenInputs 0x331de5
    // CameraManager::enterMode(2, PlayerTest::GetPlayer()->getVehicle() (vt+0x1c, PlayerTest::getVehicle
    // 0x301231), 0.0f, 0) 0x3322bd.
    virtual void cameraFollowVehicle() = 0;
    // CameraManager::enterMode(0, GetPlayer() ? GetPlayer() + 4 : NULL, 0.0f, 0) 0x3322bd.
    virtual void cameraFollowPlayer() = 0;
    // ---- ScriptManager / Mission
    virtual std::int32_t missionState() = 0;  // ScriptManager::getMission 0x33d08d ->Mission::getState 0x335c99
    virtual void missionIdle() = 0;           // ScriptManager::missionIdle 0x33d2e1
    virtual void missionFail() = 0;           // ScriptManager::missionFail 0x33e8ad
    virtual std::int32_t missionFailureCause() = 0; // ScriptManager::getMission ->Mission::failureCause 0x335c9d
    virtual std::int32_t failureCause() = 0;  // ScriptManager::getFailureCause 0x33d091 (s_failure)
    virtual bool screenPressed() = 0;         // ScriptManager::getInstance ->checkScreenPress 0x33f4c9
    virtual std::int32_t scriptState(std::int32_t id) = 0; // findScript 0x33d021 ->Script::getState 0x3390e1
    virtual void startScript(std::int32_t id) = 0; // findScript ->Script::setState(State 2, eContext -1) 0x33922d
    virtual void respawnFromBustedOrDie(bool busted) = 0; // ScriptManager::respawnFromBustedOrDie 0x33e7ed
    virtual RetailFailureCutsceneStatics &cutscenes() = 0; // GSFailure::s_bCutsceneDie / Busted / MissionFailed
    // ---- sound
    virtual void beginCutsceneSound() = 0;    // SoundManager::getInstance 0x2d40cd ->beginCutscene 0x3533b9
    virtual void endCutsceneSound() = 0;      // SoundManager::endCutscene 0x352a55
    virtual void stopSound(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) = 0; // SoundManager::stop 0x353375
    virtual void playPriorityAudio(std::int32_t id, bool loop) = 0; // SoundManager::playPriorityAudio 0x3537cd
    // ---- PlayerTest::GetPlayer 0x300dc9
    virtual bool playerDead() = 0;            // +4 vt+0x54 (Character::isDead 0x2f1f1d)
    virtual bool playerArrested() = 0;        // byte +424 (+0x1a8)
    virtual std::uint32_t playerFlags240() = 0; // +0xf0
    virtual bool playerHasVehicle() = 0;      // +4 vt+0xbc (the PlayerTest::getVehicle 0x301231 thunk) != NULL
    virtual void respawnPlayer() = 0;         // PlayerTest::Respawn 0x3049e5
    virtual void stopPlayer() = 0;            // vt+0xc (PlayerTest::Stop 0x301a3d)
    // Application +0x4c CHudManager +0x88 MiniMap: when not NULL, its +0x44 followed object =
    // GetPlayer() ? GetPlayer() + 4 : NULL.
    virtual void minimapFollowPlayer() = 0;
    virtual void unlockControls() = 0;        // Application +0x48 CControlManager::unlock 0x32d445
    // ---- AchievementManager::s_achievementManager
    virtual void recordNbArrests() = 0;       // recordNbArrests 0x345a69
    virtual bool achievementCompleted(std::int32_t id) = 0; // IsAchievementCompleted 0x344ed5
    // ---- GameObjectManager::s_gom
    virtual RetailLevelObject *firstGameObject() = 0;                    // GetFirst(0) 0x314ff5
    virtual RetailLevelObject *nextGameObject(RetailLevelObject &) = 0;  // the entry's +0xc
    virtual std::uint32_t gameObjectFlags(RetailLevelObject &) = 0;      // the entry's +4
    virtual void despawn(RetailLevelObject &) = 0;                       // GameObjectManager::despawn 0x316579
    // ---- draw2d
    // Application::GetScreenDimensions 0x2d483d {width, height}.
    virtual std::array<std::int32_t, 2> screenDimensions() = 0;
    virtual void bindVideoDriver() = 0;       // Application +0x24 device vt+0x18 (getVideoDriver)
    // IVideoDriver vt+0xc8 draw2DRectangle(SColor color, rect<s32>(0, 0, width, height), NULL).
    virtual void drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) = 0;
    virtual void setText(std::int32_t slot, std::int32_t id) = 0; // MenuManager::setText(eText, int, NULL) 0x2e564d
    // ---- StateMachine::getInstance 0x2d44c5 ->popState 0x2d63f9: the application StateMachine (OG-249).
    // It deletes this state (GSFailure::dtor, ~GSFailure); nothing of the state is read after it.
    virtual void popApplicationState() = 0;
};

// GSFailure::ctor 0x2e2052..0x2e20c2, the failure entry's cutscene after the Mission call: beginCutscene, then
//   dead (PlayerTest +4 vt+0x54):  stop(0x77, -1, 0), SetAnim(4, 0), playPriorityAudio(0x12, false)
//   arrested (PlayerTest +424):    stop(0x77, -1, 0), SetAnim(6, 0), playPriorityAudio(0x12, false)
//   otherwise:                     SetAnim(5, 0), playPriorityAudio(0x16, false)
// SoundManager::stop 0x353375 is nativeStopSoundBig(id) under flag 2 (the channel and fade are not read);
// playPriorityAudio 0x3537cd begins a second cutscene level itself, and only GSFailure::update's endCutscene
// (0x2e2164) closes one. One body for RetailGSFailure::ctor and the City Play path's failure entry
// (vulkan.cpp CityMissionHost::enterFailure, OG-455). `Host` has the RetailGSFailureHost methods of these names.
template <class Host> void retailGSFailureEnterCutscene(Host &host) {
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

// OG-471: GSFailure::update's failure cutscene start on the press (0x2e2168..0x2e22f6), after endCutscene: unless
// findScript(17)->getState() == 2 (0x2e216c..0x2e2178), the first unseen of three once-only scripts gets
// Script::setState(2, -1) 0x33922d (0x2e22c4..0x2e22ce) and its static byte is set (0x2e22d4): 0x5b (91) for a dead
// player (s_bCutsceneDie 0x4b6dbc, read at 0x2e2180 before isDead vt+0x54 at 0x2e22b4), else 0x5a (90) for an arrested
// one (s_bCutsceneBusted, 0x2e218e, before +0x1a8 at 0x2e22e0), else 0x5c (92) unconditionally (s_bCutsceneMissionFailed,
// 0x2e219c). One body for RetailGSFailure::update and the City Play path's press (vulkan.cpp). `Host` has the
// RetailGSFailureHost methods scriptState, cutscenes (die / busted / missionFailed), playerDead, playerArrested and
// startScript.
template <class Host> void retailGSFailureStartCutscene(Host &host) {
    if (host.scriptState(0x11) == 2)
        return;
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

// GSFailure (12 bytes). GSFailure() 0x2e233d: the vtable, +4 = NULL, +8 = 0.
class RetailGSFailure final : public StateBase {
  public:
    // `released` runs from the destructor (the owner forgets its live state); may be empty.
    explicit RetailGSFailure(RetailGSFailureHost &, std::function<void()> released = {});
    ~RetailGSFailure() override; // ~GSFailure 0x2e24dd / 0x2e24b1: vtable stores only

    // 0x2e1fd5: TouchScreenBase::clear, CHudManager::hide, ScriptManager::pause; +4 = new AnimObject over
    // getCinematicsHudSprite at (0, 0, 0), SetAnim(4, 0); setTouchScreenInputs(false); +8 = 1000;
    // missionIdle (Mission state 5) or missionFail; beginCutscene; dead: stop(119, -1, 0), SetAnim(4, 0),
    // playPriorityAudio(18); arrested: stop(119, -1, 0), SetAnim(6, 0), playPriorityAudio(18); else
    // SetAnim(5, 0), playPriorityAudio(22).
    void ctor(const StateMachine *) override;
    // 0x2e1f65: setText(4 / 5 / 6, -1); delete +4 when not NULL (+4 keeps its value); CHudManager::show,
    // ScriptManager::resume, CControlManager::unlock, PlayerTest::Stop.
    void dtor(const StateMachine *) override;
    // 0x2e20dd: +8 = (int)((double)+8 - timestamp); the AnimObject's Update((int)timestamp) until it is over;
    // while +8 > 0 nothing else. Then setTouchScreenInputs(true) and, on a screen press, the
    // acknowledgement: endCutscene; unless script 17 is in state 2, the first unseen failure cutscene
    // (91 death / 90 arrest / 92 mission failure); a death or an arrest respawns (recordNbArrests for an
    // arrest, respawnFromBustedOrDie unless achievement 3 is complete and 4 is not, the MiniMap follows
    // the Player, PlayerTest::Respawn, despawn every game object with +4 bit 0x80); the camera follows the
    // Player's vehicle (flags240 0x400 and a vehicle) or the Player; popState.
    void update(StateMachine *) override;
    // 0x2e1e15: a full-screen rectangle while failureCause & 6 (alpha 0x80 - +8 * 128 / 1000, blue
    // for cause bit 1, else red: see overlayColor), the AnimObject; once it is over the caption texts 4 / 5 / 6.
    void draw2d(const StateMachine *) override;
    bool isKindOf(int kind) override { return kind == 7; } // 0x2e1dd5

    // GSFailure::draw2d's rectangle: alpha = timer <= 0 ? 0x80 : 0x80 - (timer << 7) / 1000 (drawn while
    // alpha > 0), colour = (alpha & 0xff) << 24 | (failureCause bit 1 ? 0xff0000 : 0xff).
    // OG-741: the driver gives an SColor's bytes to GL as they lie in memory (glColorPointer, GL_UNSIGNED_BYTE x 4:
    // CCommonGLDriver::setupArrays 0x2c75f4; retail_sprite_globals.h), so byte 0 is the red on the screen and byte 2 the
    // blue: a death (0xff) is red, an arrest (0xff0000) blue.
    static std::int32_t overlayAlpha(std::int32_t timer);
    static std::uint32_t overlayColor(std::int32_t alpha, bool causeBit1);
    // OG-458: draw2d's rectangle as one value, for a presenter that has failureCause and +8 at hand (the City Play
    // path): the SColor of draw2DRectangle when failureCause & 6 (0x2e1e3a) and overlayAlpha(timer) > 0
    // (0x2e1e54), else nullopt. A death (s_failure 5) is red on the screen, busted (s_failure 2) blue.
    static std::optional<std::uint32_t> overlayRectangle(std::int32_t failureCause, std::int32_t timer);

    // OG-458: draw2d's MenuManager texts once the animation is over (0x2e1eb2..0x2e1f44). Text 4 is deathCaption
    // for failureCause bit 2 (0x2e1eb6, a death: s_failure 5), else arrestCaption for bit 1 (0x2e1f1a), else
    // missionCaption; text 5 (the reason, Mission::failureCause) is set only with missionCaption, -1 otherwise.
    // Text 6 is pressPrompt while +8 < 0 and +8 bit 9 is set (0x2e1ee0 / 0x2e1f02), else -1.
    static constexpr std::int32_t deathCaption = 0x305a;
    static constexpr std::int32_t arrestCaption = 0x305d;
    static constexpr std::int32_t missionCaption = 0x304d;
    static constexpr std::int32_t pressPrompt = 0x5001;
    static std::int32_t captionText(std::int32_t failureCause);
    static bool captionHasReason(std::int32_t failureCause) { return captionText(failureCause) == missionCaption; }
    // OG-460: text 5's id, Mission::failureCause (0x2e1f2e) with missionCaption, else -1 (0x2e1ed8).
    static std::int32_t reasonText(std::int32_t failureCause, std::int32_t missionFailureCause) {
        return captionHasReason(failureCause) ? missionFailureCause : -1;
    }
    static bool promptShown(std::int32_t timer) { return timer < 0 && (static_cast<std::uint32_t>(timer) & 0x200u); }

    // Field views.
    bool hasAnimation() const { return animation; } // +4 != NULL
    std::int32_t timer() const { return timerMs; }  // +8
    // Native: true once ctor(sm) ran (_pushState calls it after the push, so the machine owns the state).
    bool entered() const { return enteredFlag; }

  private:
    RetailGSFailureHost &host;
    std::function<void()> releasedCallback;
    bool enteredFlag = false;
    bool animation = false;     // +4 (the AnimObject is the host's)
    std::int32_t timerMs = 0;   // +8
};

// StateMachine::pushState<GSFailure> 0x33e775: operator new(0xc), GSFailure() 0x2e233d, _pushState 0x2d65dd
// (the state below pauses, then GSFailure::ctor). Returns the pushed state (owned by the machine).
// `created` (may be empty) sees the new state before _pushState, so an owner can record a state whose ctor
// throws (pushed and owned by the machine); a refused push deletes it (`released` runs).
RetailGSFailure &retailPushGSFailure(StateMachine &, RetailGSFailureHost &, std::function<void()> released = {},
                                     const std::function<void(RetailGSFailure &)> &created = {});
