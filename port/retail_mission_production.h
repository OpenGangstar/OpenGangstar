#pragma once

// OG-147: the renderer-independent pieces of the production mission integration (MISSIONS.md,
// "Production"). vulkan.cpp binds the ported Mission, Reward, Revive and Checkpoint through these;
// everything here follows matched original source and is tested in tests/retail_mission_production.cpp.

#include "retail_hud.h"
#include "retail_mission_lifecycle.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

// The retail game update. The original runs ScriptManager::update (Mission::update, AnimObject
// updates, Revive::update) once per Application frame with that frame's integer elapsed time;
// production frames carry arbitrary deltas. advance() splits a production delta into updates of
// 1000 / frameRate ms. Each update's integer elapsed is the difference of the floors of the
// accumulated time, so the elapsed values always sum to the whole milliseconds that passed.
class RetailMissionClock {
public:
    explicit RetailMissionClock(int32_t frameRate);
    std::vector<int32_t> advance(double deltaMs);
    double pendingMs() const { return pending; }

private:
    double step;
    double pending = 0; // time not yet given to an update
    double total = 0;   // time given to updates
};

// ScriptManager::introAnimation (an AnimObject) over ScriptManager::introSprite: Mission::start's
// loadIntroSprite (delete introSprite; introSprite = new ASprite(name); MakeImage; +33 = false;
// introAnimation.sprite = introSprite; Reset(); SetPosition(0, 0, 0)), SetAnim 0x3493d9,
// Restart 0x3493cd (frame = 0), IsAnimOver 0x349445, Update 0x349639 and Draw 0x34950d's AFrame.
// The sprites are the ones production loaded for its mission titles (`sprites`, by file name).
class RetailMissionIntro {
public:
    std::map<std::string, RetailSprite, std::less<>> sprites;

    void load(const std::string& name);  // throws when production has no such sprite loaded
    void setAnim(int32_t id) { animation.setAnim(id); }
    void restart() { animation.frame = 0.0f; }
    int32_t current() const { return animation.animation; }
    bool over() const;
    void update();
    // AnimObject::Draw: ASprite::GetAFrame(animation, (int)frame). nullopt when Draw paints nothing.
    std::optional<int32_t> drawnFrame() const;
    const std::string& spriteName() const { return name; }

private:
    const RetailSprite* sprite() const; // introSprite: the loaded sprite named `name`, or null
    const RetailSprite& requireSprite() const;
    std::string name;
    RetailAnimObject animation;
};

// MenuManager::setText(eText, int, 0) 0x2e564d and setText(eText, const char*, 0) 0x2e51fd: the text
// slot store the Mission, Revive and Message callees write. Production reads it to present slot 9
// (message172 text) and slot 11 (the mission title); see MISSIONS.md for the slots it does not draw.
struct RetailMenuTexts {
    std::map<int32_t, RetailHudText> slots;
    void set(const RetailHudText& text) { slots[text.slot] = text; }
    void setId(int32_t slot, int32_t id) { set({slot, true, id, std::nullopt}); }
    std::optional<int32_t> id(int32_t slot) const; // the id of a byId slot, nullopt otherwise
};

// The statements of ScriptManager::update 0x33f511 that reach Mission, the intro animation and
// Revive, in source order (SCRIPT_VM.md steps 1, 6, 7 and 10). Steps 2-5, 8 and 9 and the script
// loop of step 7 belong to the per-site RetailScriptExecution runs of production.
class RetailMissionManagerHost {
public:
    virtual ~RetailMissionManagerHost() = default;
    virtual uint32_t playerFlags() = 0;      // PlayerTest::flags240 (0x4000 dead, 0x2000 exempt)
    virtual bool playerUnknown424() = 0;     // PlayerTest +424 (busted)
    // setState(0), popAll(false), Mission::idle, camera shake 0, setText(2, -1), hideDialogArrow,
    // cinematicCharacterAnimation->SetAnim(-1), pushState<GSFailure>, in that order.
    virtual void enterFailure() = 0;
    virtual void rewindRunningScripts() = 0; // ScriptManager::rewindRunningScripts
    virtual int32_t introAnimation() = 0;    // introAnimation->animation
    virtual bool introAnimationOver() = 0;   // introAnimation->IsAnimOver
    virtual void updateIntroAnimation(int32_t elapsed) = 0; // introAnimation->Update
    virtual bool updateRevive(int32_t elapsed) = 0; // revive && revive->update(); true deletes it
};

class RetailMissionManager {
public:
    void update(RetailMission& mission, RetailMissionHost& missionHost, RetailMissionManagerHost& world,
                int32_t elapsed);
    void pause() { paused = true; }   // ScriptManager::pause 0x33d105 (no achievement widget here)
    void resume() { paused = false; } // ScriptManager::resume 0x33cffd
    bool isPaused() const { return paused; }
    int32_t failure() const { return failureFlags; } // s_failure

private:
    bool paused = false;
    int32_t failureFlags = 0;
};

// The mission call of GSFailure::ctor 0x2e1fd5 (matched): Mission state 5 runs
// ScriptManager::missionIdle, every other state ScriptManager::missionFail.
void retailFailureEnterMission(RetailMission& mission, RetailMissionHost& host);
