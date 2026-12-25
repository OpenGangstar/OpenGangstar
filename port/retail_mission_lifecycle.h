#pragma once

// OG-119 original mission lifecycle (MISSIONS.md): Mission (Mission.cpp: load 0x335e61, start
// 0x3363d1, update 0x3365f1, end 0x336961, draw 0x33620d, fail 0x335d8d, idle 0x3365a5 and the
// accessors), Checkpoint (Checkpoint.cpp: Load 0x2f7601, Update 0x2f76f1, enable 0x2f7569, show
// 0x2f7809, hide 0x2f77b9), Reward (Reward.cpp: setMessage 0x32ad75, update 0x32addd) and Revive
// (Revive.cpp: ctor 0x338e79, update 0x338c41). Every function is `matched` in functions.tsv; the
// port follows the matched C++ statement by statement and was compared with the original ARM
// execution (tests/retail_mission_lifecycle.cpp). Every world callee is a host method that names
// its original callee; there are no defaults.

#include "game_assets.h"
#include "script_program.h"
#include "retail_mission.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

class RetailMissionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The callees of Mission.cpp outside Mission itself, in source order of first use.
class RetailMissionHost {
public:
    virtual ~RetailMissionHost() = default;
    virtual void clearInCutscene() = 0;                       // bIsInCutscene = false
    virtual void sampleAndSave() = 0;   // SaveGame game; game.SampleAndSave(SaveGame::GetDefaultFilename())
    virtual void setText(int32_t slot, int32_t textId) = 0;   // MenuManager::setText(eText, int, 0) 0x2e564d
    virtual void setTouchScreenInputs(bool enabled) = 0;      // CameraManager::setTouchScreenInputs 0x331de5
    // delete introSprite; introSprite = new ASprite(name); MakeImage(0, 0); +33 = false;
    // introAnimation.sprite = introSprite; Reset(); SetPosition(0, 0, 0).
    virtual void loadIntroSprite(const std::string& name) = 0;
    virtual void setIntroAnimation(int32_t animation) = 0;    // introAnimation.SetAnim 0x3493d9
    virtual void restartIntroAnimation() = 0;                 // introAnimation.Restart 0x3493cd
    virtual int32_t introAnimation() = 0;                     // introAnimation.animation (+0x10)
    virtual bool introAnimationOver() = 0;                    // introAnimation.IsAnimOver 0x349445
    virtual void updateIntroAnimation(int32_t elapsed) = 0;   // introAnimation.Update 0x349639
    virtual void drawIntroAnimation() = 0;                    // introAnimation.Draw 0x34950d
    virtual void soundStop(int32_t sound) = 0;                // SoundManager::stop(sound, -1, 0) 0x353375
    virtual void playPriorityAudio(int32_t sound) = 0;        // SoundManager::playPriorityAudio(sound, false) 0x3537cd
    // SoundManager +140 = true; playEx(sound, 0, loop, 1.0f, 0, true, 1.0f, 0) 0x352b69; +140 = false.
    virtual void playSound(int32_t sound, bool loop) = 0;
    virtual bool hudVisible() = 0;                            // CHudManager::isVisible 0x3235d5
    virtual void hideHud() = 0;                               // CHudManager::hide 0x323d69
    virtual void showHud() = 0;                               // CHudManager::show 0x3235b1
    virtual void resetWantedLevel() = 0;                      // WantedLevelManager::resetWantedLevel 0x342f7d
    virtual bool screenPressed() = 0;                         // ScriptManager::checkScreenPress 0x33f4c9
    virtual bool blockingCommandsSkipped() = 0;               // ScriptManager::areBlockingCommandsSkipped 0x33d03d
    virtual bool inCinematic() = 0;                           // ScriptManager::isInCinematic 0x33d04d
    virtual void unloadAllSounds() = 0;                       // nativeUnloadAllSounds 0x2d232d
    virtual void clearPhotoTargets() = 0;                     // PlayerTest::clearPhotoTargets 0x301061
    virtual void addCash(int32_t amount, int32_t durationMs) = 0; // PlayerTest::addCash 0x301389
    virtual void recordMissionCash(int32_t amount) = 0;       // AchievementManager::recordMissionCash 0x345b65
    virtual void recordMissionEnded() = 0;                    // AchievementManager::recordMissionEnded 0x3459dd
    virtual int32_t ambientSound() = 0;                       // PlayerTest::getAmbientSound 0x300e0d
    // conditions[index] of the registered IMissionCondition objects (Mission +0xc4).
    virtual bool evaluateCondition(int32_t index, int32_t elapsed) = 0; // IMissionCondition::evaluate (vt+8)
    virtual int32_t conditionCause(int32_t index) = 0;        // IMissionCondition::cause (vt+0x10)
    virtual void drawCondition(int32_t index) = 0;            // IMissionCondition::draw (vt+0xc)
    virtual void deleteCondition(int32_t index) = 0;          // delete conditions[index] (vt+4)
    virtual std::array<int32_t, 2> screenDimensions() = 0;    // Application::GetScreenDimensions 0x2d483d
    // IVideoDriver::draw2DRectangle(SColor(alpha, 0, 0, 0), rect(0, 0, width, height), 0) (vt+0xc8).
    virtual void drawRectangle(uint8_t alpha, int32_t width, int32_t height) = 0;
};

// Mission::message 0x336345: the one implementation, also used by the Script VM adapter.
// playMessageSound is SoundManager::playEx(224, 0, false, ...) with +140 set.
template <class PlaySound> void retailMissionMessage(RetailMissionTextState& text, int32_t id, PlaySound&& playMessageSound)
{
    if (text.currentMessage != id) {
        text.currentMessage = id; // setTextToPrint
        if (id != -1) playMessageSound();
    }
    text.unknown12 = text.unknown8 = id != -1 ? 3000 : 0;
    // CHudManager::message172->setMessage(currentMessage, unknown12, eText 9).
    text.hud = {text.currentMessage, text.unknown12, 9};
    ++text.hudRequests;
}

// Mission (Mission.h). currentMessage, unknown8, unknown12 and lastObjectiveText live in the shared
// RetailMissionTextState (the one Mission's message/objective state the Script VM already uses);
// message172 requests are recorded there (`hud`, `hudRequests`, `hudClears`).
class RetailMission {
public:
    explicit RetailMission(RetailMissionTextState& text) : text(text) {}

    // Mission::load 0x335e61 over the records loadCityMissions (city_assets) decoded from
    // Missions.gmap, the reader of the same Structs::Mission::Read 0x335e0d fields.
    void load(std::vector<CityMissionDefinition> records);
    bool start(RetailMissionHost& host, int32_t id, int32_t duration); // 0x3363d1
    void update(RetailMissionHost& host, int32_t elapsed);              // 0x3365f1
    bool end(RetailMissionHost& host);                                  // 0x336961
    void draw(RetailMissionHost& host);                                 // 0x33620d
    void fail(RetailMissionHost& host);                                 // 0x335d8d
    void idle(RetailMissionHost& host);                                 // 0x3365a5
    void message(RetailMissionHost& host, int32_t id);                  // 0x336345
    bool objective(RetailMissionHost& host, int32_t id, bool silent);   // 0x3363bd
    bool registerCondition();             // 0x335c4d: true when the condition took slot conditionCount
    void clearConditions(RetailMissionHost& host);                      // 0x335c65

    int32_t registeredConditions() const { return conditionCount; }     // Mission +228
    int32_t getState() const { return state; }                          // 0x335c99
    int32_t failureCause() const { return lastFailureCause; }           // 0x335c9d
    int32_t failureCount() const { return failures; }                   // 0x335ca5
    void setFailureCount(int32_t count) { failures = count; }           // 0x335cbd
    void skipFadeOut() { skipFade = true; }                             // 0x335cad
    void resumeFadeOut() { skipFade = false; }                          // 0x335cb5
    int32_t getLastObjectiveText() const { return state == 4 ? text.lastObjectiveText : -1; } // 0x335c35
    int32_t getCurrentMessage() const { return text.currentMessage; }   // 0x335c49
    const CityMissionDefinition* mission(int32_t index) const;          // 0x335c19
    int32_t missionCount() const { return static_cast<int32_t>(missions.size()); }

    // Mission fields (offsets of the retail object).
    struct Fields {
        int32_t currentMissionId;   // +4
        int32_t unknown16;          // +16 fade direction (1 fades in)
        int32_t state;              // +28
        int32_t conditionCount;     // +228
        int32_t lastFailureCause;   // +232
        int32_t failures;           // +236
        bool hudWasVisible;         // +240 (unknown240)
        bool skipFade;              // +241
        std::string introSpriteName; // +124
    };
    Fields fields() const;
    void setFields(const Fields& value);
    RetailMissionTextState& textState() const { return text; }

private:
    void setTextToPrint(int32_t id) { text.currentMessage = id; }   // 0x335c11
    void hudMessage(int32_t id, int32_t duration, int32_t slot);   // Message::setMessage(int, int, eText) 0x329189
    void hudClear(bool clearAnimation);                            // Message::clearMessage 0x328e7d
    const CityMissionDefinition& current() const;

    RetailMissionTextState& text;
    int32_t currentMissionId = -1;
    int32_t unknown16 = 1;
    int32_t state = 0;
    std::string introSpriteName;
    std::vector<CityMissionDefinition> missions;
    int32_t conditionCount = 0;
    int32_t lastFailureCause = -1;
    int32_t failures = 0;
    bool hudWasVisible = false;
    bool skipFade = false;
};

// OG-149: the one way a condition object enters or leaves Mission +0xc4 (MISSIONS.md, "Condition
// ownership"). `conditions` holds the condition objects; Mission::conditionCount is their count.
// ScriptManager::missionRegisterCondition 0x33e869: Mission::registerCondition 0x335c4d takes the
// next slot, and only a condition that took one is added to the list (a ninth is dropped from
// both), so slot i stays list entry i. Returns whether the Mission took it; throws
// RetailMissionError when the Mission's count and the list disagree afterwards.
bool retailMissionRegisterCondition(RetailMission& mission, RetailMissionConditions& conditions,
                                    const CityScriptCommand& command);
bool retailMissionRegisterCondition(RetailMission& mission, RetailMissionConditions& conditions,
                                    RetailMissionCondition condition, std::string target, int32_t failureCause,
                                    std::function<void()> destructor = {}); // OG-753: RetailMissionConditions::add
// ScriptManager::missionClearConditions 0x33e855 -> Mission::clearConditions 0x335c65, whose
// in-order deletes (host.deleteCondition) empty the list. Throws RetailMissionError when a
// condition is left in the list afterwards.
void retailMissionClearConditions(RetailMission& mission, RetailMissionHost& host,
                                  const RetailMissionConditions& conditions);

// ---- Checkpoint ----

// Checkpoint::Load 0x2f7601 after Transformation::Load: the four stores from the record the OG-116
// Structs::Checkpoint::Read 0x315585 reader produced (RetailCheckpointRecord of
// RetailGameObjectManager::loadGameObject, retail_game_object_manager.h; a template so this header
// does not pull in the physics library).
template <class CheckpointRecord> RetailScriptCheckpointFields retailCheckpointLoad(const CheckpointRecord& record)
{
    // radius (+84) = data.unknown88; +88 = data.unknown84; +92 = data.unknown80; +96 = data.unknown92.
    return {record.unknown88, record.unknown84, record.unknown80, record.unknown92};
}

class RetailCheckpointHost {
public:
    virtual ~RetailCheckpointHost() = default;
    virtual std::array<float, 3> position() = 0;          // LevelObject::GetPosition (vt+0x30)
    virtual std::array<float, 3> cameraPosition() = 0;    // CameraManager::getCamera()->getPosition() (vt+0xb0)
    virtual void show() = 0;                              // Checkpoint::show (vt+0xa0)
    virtual void hide() = 0;                              // Checkpoint::hide (vt+0xa4)
    virtual void levelObjectUpdate(int32_t elapsed) = 0;  // LevelObject::Update 0x316cc1
    // show/hide callees.
    virtual bool hasSceneNodePool() = 0;                  // s_nodePoolID[metatype] != 0xff
    virtual void grabSceneNode() = 0;                     // grabSceneNode(0, 0) (vt+0)
    virtual void dropSceneNode() = 0;                     // dropSceneNode (vt+4)
    virtual void removeFromObjectList() = 0;              // objectList->Remove(this) (vt+0xc)
    virtual void addToGameObjects(int32_t list) = 0;      // GameObjectManager::Add(this, list) 0x31502d
    // enable callees.
    virtual void levelObjectEnable() = 0;                 // LevelObject::enable 0x316f55
    virtual bool tutorialsEnabled() = 0;                  // ScriptManager +78
    virtual int32_t metatype() = 0;                       // LevelObject::GetMetatype 0x316a51
    virtual int32_t missionFailureCount() = 0;            // Mission::failureCount 0x335ca5
    virtual bool inCinematic() = 0;                       // ScriptManager::isInCinematic 0x33d04d
    virtual void setTutorialIds(int32_t title, int32_t text) = 0; // MenuManager::setTutorialIds 0x2e3e8d
    virtual int32_t menuDepth() = 0;                      // MenuManager::getDepth 0x2e465d
    virtual void menuPopAll() = 0;                        // MenuManager::popAll(false) 0x2e6461
    virtual void menuPushTutorial() = 0;                  // MenuManager::push("Tutorial", true) 0x2e64bd
};

// The Checkpoint state these functions read and write: LevelObject +4 flags (bit 2 shown) and the
// class static s_bTutoCallContact.
struct RetailCheckpoint {
    uint32_t flags = 0;
    void update(RetailCheckpointHost& host, int32_t elapsed);  // 0x2f76f1
    void show(RetailCheckpointHost& host);                     // 0x2f7809
    void hide(RetailCheckpointHost& host);                     // 0x2f77b9
    static void enable(RetailCheckpointHost& host, bool& tutoCallContact); // 0x2f7569
};

// ---- Reward (HUD component +180) ----

class RetailRewardHost {
public:
    virtual ~RetailRewardHost() = default;
    virtual bool inCinematic() = 0;                 // ScriptManager::isInCinematic 0x33d04d
    virtual void setAnimation(int32_t id) = 0;      // animation->SetAnim 0x3493d9
    virtual void updateAnimation(int32_t elapsed) = 0; // animation->Update (AnimObject vt+0)
    virtual bool animationOver() = 0;               // animation->IsAnimOver 0x349445
    virtual void setCash(int32_t amount) = 0;       // Cash::SetCash 0x3279f1
    virtual void showCash() = 0;                    // cash->show (Cash vt+0x10)
    virtual void hideCash() = 0;                    // cash->hide (Cash vt+0xc)
};

struct RetailReward {
    explicit RetailReward(int32_t rewardAnimation) : rewardAnimation(rewardAnimation) {}
    void setAnim(RetailRewardHost& host, int32_t id);                        // 0x32ad65
    void setMessage(RetailRewardHost& host, int32_t amount, int32_t duration); // 0x32ad75
    void update(RetailRewardHost& host, double elapsed);                    // 0x32addd

    int32_t rewardAnimation;       // +0x3c
    int32_t timer = -1;            // +0x40
    int32_t currentAnimation = -1; // +0x44
    bool countingDown = false;     // +0x48
    bool active = false;           // +0x50
};

// ---- Revive ----

class RetailReviveHost {
public:
    virtual ~RetailReviveHost() = default;
    enum Animation : int32_t { cashLost = 0, cashRemaining = 1 };
    // Construction (0x338e79).
    virtual int32_t wantedLevel() = 0;              // WantedLevelManager +8
    virtual int32_t playerCash() = 0;               // PlayerTest +0x1a4
    virtual void setCash(int32_t amount) = 0;       // Cash::SetCash 0x3279f1
    virtual void placeCash() = 0;                   // Cash::AlignLeft 0x327a4d, Cash::SetPosition(8, 152) 0x3279e9
    virtual void subCash(int32_t amount) = 0;       // PlayerTest::subCash 0x30189d
    // update (0x338c41).
    virtual void setPlayerCash(int32_t amount) = 0; // PlayerTest::setCash 0x300ded
    virtual void lockAllWeapons() = 0;              // WeaponManager::lockAllWeapons 0x3319a1
    virtual void clearContextArmor() = 0;           // PlayerTest::setContextArmor(0): +0x1fc[+0x1ac] = 0
    virtual bool skipButtonVisible() = 0;           // ScriptManager::isSkipButtonVisible 0x33d071
    virtual void hideSkipButton() = 0;              // ScriptManager::hideSkipButton 0x33d195
    virtual int32_t scriptState(int32_t script) = 0; // findScript(script)->getState() 0x3390e1
    virtual void lockSwitchWeapon() = 0;            // PlayerTest::lockSwitchWeapon 0x300e6d
    virtual void unlockSwitchWeapon() = 0;          // PlayerTest::unlockSwitchWeapon 0x300e79
    virtual void switchHudWeapon() = 0;             // CHudManager::switchWeapon 0x3238ad
    virtual int32_t cash() = 0;                     // Cash::GetCash 0x3279f5
    virtual void showCash() = 0;                    // cash->show (Cash vt+0x10)
    virtual int32_t animation(Animation which) = 0; // AnimObject +0x10
    virtual void setAnimation(Animation which, int32_t id) = 0;        // SetAnim 0x3493d9
    virtual bool animationOver(Animation which) = 0;                   // IsAnimOver 0x349445
    virtual void updateAnimation(Animation which, int32_t elapsed) = 0; // Update (vt+0)
    virtual void clearTextString(int32_t slot) = 0; // MenuManager::setText(eText, (const char*)0, 0) 0x2e51fd
    virtual int32_t keepWeaponsCost() = 0;          // WeaponManager::getKeepWeaponsWhenBustedCost 0x331a09
    virtual bool richAsCroesus() = 0;               // PlayerTest::isRichAsCroesus 0x300de5
    virtual void pushBustedMenu() = 0;              // StateMachine::pushState<GSBustedMenu>
};

class RetailRevive {
public:
    // Revive::Revive(bool) 0x338e79; `text` receives the message172 request of update.
    RetailRevive(RetailReviveHost& host, RetailMissionTextState& text, bool busted);
    // OG-757: the Revive of the game before the quit to the main menu goes on in the next one (RetailScriptManagerKept).
    struct Words {
        int32_t state;             // +0
        bool busted;               // +0x10
        int32_t cashAnimationTime; // +0x14
        int32_t penalty;
    };
    RetailRevive(RetailMissionTextState& text, const Words& kept)
        : state(kept.state), busted(kept.busted), cashAnimationTime(kept.cashAnimationTime), penalty(kept.penalty),
          text(text) {}
    Words words() const { return {state, busted, cashAnimationTime, penalty}; }
    bool update(RetailReviveHost& host, int32_t elapsed); // 0x338c41
    void finishCashLostAnims() { cashAnimationTime = 0; } // 0x338b55

    int32_t state = 0;             // +0
    bool busted;                   // +0x10
    int32_t cashAnimationTime = 0; // +0x14
    int32_t penalty = 0;           // the Cash::SetCash value of the constructor

private:
    RetailMissionTextState& text;
};
