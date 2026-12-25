#pragma once

// OG-217 (cluster K30, HOST_INVENTORY.md): the production RetailMissionHost, the callees of the ported
// Mission (retail_mission_lifecycle.h: Mission::idle / start / update / end / fail / draw /
// clearConditions / message) outside Mission.cpp. The session boundary (K02, world_host_boundary.h)
// returns it as RetailSessionBoundary::missionHost(), which ScriptManager::missionIdle 0x33d2e1 (the
// first statement of ScriptManager::resetGame 0x33ed95) passes to Mission::idle 0x3365a5. Each method
// and its native owner (MISSIONS.md "OG-217"):
//
//   clearInCutscene        bIsInCutscene 0x4b67b0 = false (Mission::start / end / fail store the byte)
//   sampleAndSave          SaveGame game; SampleAndSave(SaveGame::GetDefaultFilename()) 0x344821:
//                          RetailSaveGame (retail_save.h) over the save directory and the K41 RetailSaveSource
//   setText                MenuManager::setText(eText, int, 0) 0x2e564d: the application RetailMenuManager
//   setTouchScreenInputs   CameraManager::setTouchScreenInputs 0x331de5: the application RetailCameraManager
//   loadIntroSprite        Mission::start's `delete introSprite (+0x78); introSprite = new ASprite(name);
//                          MakeImage(0, 0); introSprite +0x21 = 0; introAnimation.sprite = introSprite;
//                          Reset(); SetPosition(0, 0, 0)`: readRetailSprite over CResFileManager, the
//                          AnimObject::Reset 0x34934d / SetPosition 0x3493c1 bodies on Mission +0x20
//   setIntroAnimation      AnimObject::SetAnim 0x3493d9 (RetailAnimObject::setAnim)
//   restartIntroAnimation  AnimObject::Restart 0x3493cd (frame = 0)
//   introAnimation         Mission +0x30 (introAnimation.animation)
//   introAnimationOver     AnimObject::IsAnimOver 0x349445 (RetailAnimObject::isAnimOver over introSprite)
//   updateIntroAnimation   AnimObject::Update 0x349639 = UpdateFrame 0x3495b1 (elapsed unread)
//   drawIntroAnimation     AnimObject::Draw 0x34950d (RetailAnimObject::draw), recorded for the renderer
//   soundStop / playPriorityAudio / playSound / unloadAllSounds
//                          SoundManager::stop 0x353375 / playPriorityAudio 0x3537cd / playEx 0x352b69 with
//                          +140 set, nativeUnloadAllSounds 0x2d232d: the K12 RetailWorldMissionSound
//   hudVisible / hideHud / showHud  CHudManager::isVisible 0x3235d5 / hide 0x323d69 / show 0x3235b1:
//                          the session's K11 RetailWorldHud
//   resetWantedLevel       WantedLevelManager::getInstance 0x2dba05 ->resetWantedLevel 0x342f7d: the
//                          session's WantedLevelManager (RetailSessionHost::resetWantedLevel)
//   screenPressed          ScriptManager::checkScreenPress 0x33f4c9 over Application +0x2c TouchScreenBase
//                          and Application::GetScreenDimensions 0x2d483d
//   blockingCommandsSkipped  ScriptManager::areBlockingCommandsSkipped 0x33d03d (+0x14 > 0)
//   inCinematic            ScriptManager::isInCinematic 0x33d04d over the session's ScriptManager +0x10
//   clearPhotoTargets      PlayerTest::clearPhotoTargets 0x301061 (the +0x1e4 irr::core::array clear)
//   addCash                PlayerTest::addCash 0x301389: CHudManager +0xb4 Reward::setMessage 0x32ad75
//                          (RetailReward over the K31 RetailRewardHost), PlayerTest +0x1a4 += amount
//   recordMissionCash / recordMissionEnded  AchievementManager 0x345b65 / 0x3459dd (the session's K13 state)
//   ambientSound           PlayerTest::getAmbientSound 0x300e0d (RetailPlayerObject::getAmbientSound)
//   evaluateCondition / conditionCause / drawCondition / deleteCondition
//                          the IMissionCondition objects of Mission +0xc4 (vt+8 / +0x10 / +0xc / +4): the
//                          OG-147 RetailMissionConditions this host owns for the session's Mission, through
//                          RetailMissionConditionSlots; each evaluate reads ScriptManager::isInCinematic,
//                          the Player's GetPosition and the K33 script-object targets
//   screenDimensions       Application::GetScreenDimensions 0x2d483d (device +0x24 ->getVideoDriver vt+0x18
//                          ->getScreenSize vt+0xf0): the application's screen
//   drawRectangle          IVideoDriver::draw2DRectangle(SColor(alpha, 0, 0, 0), rect(0, 0, w, h), 0)
//                          (vt+0xc8), recorded for the renderer
//
// The other-cluster callees are dependencies, never defaults: K12 sound, K31 Reward host, K33 targets,
// K41 SaveGame source and the application screen size (RetailWorldMissionDependencies).
//
// vulkan.cpp CityMissionHost implements the same interface over the city playback; OG-151 replaces it
// with this host (MISSIONS.md "OG-217": the method-by-method duplicate analysis).

#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_sprite.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ResourceFileSystem;
class RetailAchievementState;
class RetailCameraManager;
class RetailLevelObject;
class RetailMenuManager;
class RetailSaveSource;
class RetailWorldHud;
class RetailWorldSession;
class TouchScreenBase;
struct RetailPlayerWeaponState;

// K12 (SoundManager and the Android media player), the four sound callees of Mission.cpp.
class RetailWorldMissionSound {
  public:
    virtual ~RetailWorldMissionSound() = default;
    virtual void stop(std::int32_t sound) = 0;              // SoundManager::stop(sound, -1, 0) 0x353375
    virtual void playPriorityAudio(std::int32_t sound) = 0; // SoundManager::playPriorityAudio(sound, false) 0x3537cd
    // SoundManager +140 = 1; playEx(sound, NULL, loop, 1.0f, 0, true, 1.0f, NULL) 0x352b69; +140 = 0.
    virtual void play(std::int32_t sound, bool loop) = 0;
    virtual void unloadAllSounds() = 0;                     // nativeUnloadAllSounds 0x2d232d (GLMediaPlayer)
};

// K33: the world object a mission condition's script name designates (its position and the dead /
// exploded / photographed reads the condition objects make); nullopt when no such object exists.
class RetailWorldMissionTargets {
  public:
    virtual ~RetailWorldMissionTargets() = default;
    virtual std::optional<RetailMissionTargetState> target(std::string_view name) = 0;
};

// The other-cluster and application owners of the K30 callees (borrowed; each outlives the host).
struct RetailWorldMissionDependencies {
    RetailWorldMissionSound &sound;     // K12
    RetailSaveSource &saveSource;       // K41: what SaveGame::SampleAndSave reads
    RetailReward &reward;               // CHudManager +0xb4 (Reward(huds.bsprite, 13), Application::Init)
    RetailRewardHost &rewardHost;       // K31: the Reward object's callees
    RetailWorldMissionTargets &targets; // K33
    // Application::GetScreenDimensions 0x2d483d: the video driver's screen size {width, height}.
    std::function<std::array<std::int32_t, 2>()> screenDimensions;
};

// The session owners the Mission callees read (K01 / K02). The Player rows are PlayerTest::GetPlayer
// 0x300dc9 reads: implementations throw while GetPlayer is NULL (the original dereferences it).
// OG-321: it is also the RetailMissionPlayer MissionConditionStayWithin::evaluate 0x33820d reads
// (PlayerTest +0xf0, getVehicle, the Vehicle's and the Player's GetPosition); the host binds it to its
// condition list (RetailMissionConditions::bindPlayer).
class RetailWorldMissionSession : public RetailMissionPlayer {
  public:
    ~RetailWorldMissionSession() override = default;
    virtual bool inCinematic() = 0;             // ScriptManager::isInCinematic 0x33d04d
    virtual bool blockingCommandsSkipped() = 0; // ScriptManager::areBlockingCommandsSkipped 0x33d03d
    virtual void resetWantedLevel() = 0;        // WantedLevelManager::getInstance()->resetWantedLevel 0x342f7d
    virtual RetailPlayerWeaponState &playerWeaponWords() = 0;          // PlayerTest +0x1a0 / +0x1a4
    virtual void clearPlayerPhotoTargets() = 0;                        // PlayerTest::clearPhotoTargets 0x301061
    virtual std::int32_t playerAmbientSound() = 0;                     // PlayerTest::getAmbientSound 0x300e0d
    std::array<float, 3> playerPosition() override = 0;                // (PlayerTest + 4) vt+0x30 GetPosition
    virtual RetailAchievementState &achievements() = 0;                // AchievementManager (K13)
};

// RetailWorldMissionSession over the production RetailWorldSession: host() (the ScriptManager and
// WantedLevelManager), player() (GS3DStuff::playerTest) and achievementState(). The session is resolved
// per call (it is built after the hosts it borrows).
class RetailWorldMissionSessionBinding final : public RetailWorldMissionSession {
  public:
    explicit RetailWorldMissionSessionBinding(std::function<RetailWorldSession &()> session)
        : session(std::move(session)) {}
    bool inCinematic() override;
    bool blockingCommandsSkipped() override;
    void resetWantedLevel() override;
    RetailPlayerWeaponState &playerWeaponWords() override;
    void clearPlayerPhotoTargets() override;
    std::int32_t playerAmbientSound() override;
    std::array<float, 3> playerPosition() override;
    std::uint32_t playerFlags240() override;
    bool playerHasVehicle() override;
    std::array<float, 3> playerVehiclePosition() override;
    RetailAchievementState &achievements() override;

  private:
    std::function<RetailWorldSession &()> session;
};

struct RetailWorldMissionOwners {
    RetailWorldMissionSession &session; // K01 / K02
    ResourceFileSystem &files;          // CResFileManager (ASprite(name)) and the save directory
    RetailMenuManager &menu;            // MenuManager::getInstance
    RetailCameraManager &camera;        // CameraManager::getInstance
    TouchScreenBase &touchScreen;       // Application +0x2c
    bool &inCutscene;                   // bIsInCutscene 0x4b67b0
    RetailWorldHud &hud;                // K11: CHudManager (Application +0x4c)
    RetailWorldMissionDependencies dependencies;
};

// One driver draw of Mission::draw 0x33620d, in issue order, for the renderer that presents the
// 2D overlay (the original draws immediately through IVideoDriver / ASprite).
struct RetailMissionOverlayDraw {
    enum class Op : std::uint8_t {
        rectangle,  // draw2DRectangle(SColor(alpha, 0, 0, 0), rect(0, 0, width, height), NULL)
        introFrame, // introAnimation.Draw(): `commands` (ASprite::PaintAFrame of introSprite)
    };
    Op op = Op::rectangle;
    std::uint8_t alpha = 0;
    std::int32_t width = 0, height = 0;
    RetailHudDrawList commands;
};

class RetailWorldMissionHost final : public RetailMissionHost {
  public:
    explicit RetailWorldMissionHost(RetailWorldMissionOwners owners);
    ~RetailWorldMissionHost() override;
    RetailWorldMissionHost(const RetailWorldMissionHost &) = delete;
    RetailWorldMissionHost &operator=(const RetailWorldMissionHost &) = delete;

    void clearInCutscene() override;
    void sampleAndSave() override;
    void setText(std::int32_t slot, std::int32_t textId) override;
    void setTouchScreenInputs(bool enabled) override;
    void loadIntroSprite(const std::string &name) override;
    void setIntroAnimation(std::int32_t animation) override;
    void restartIntroAnimation() override;
    std::int32_t introAnimation() override;
    bool introAnimationOver() override;
    void updateIntroAnimation(std::int32_t elapsed) override;
    void drawIntroAnimation() override;
    void soundStop(std::int32_t sound) override;
    void playPriorityAudio(std::int32_t sound) override;
    void playSound(std::int32_t sound, bool loop) override;
    bool hudVisible() override;
    void hideHud() override;
    void showHud() override;
    void resetWantedLevel() override;
    bool screenPressed() override;
    bool blockingCommandsSkipped() override;
    bool inCinematic() override;
    void unloadAllSounds() override;
    void clearPhotoTargets() override;
    void addCash(std::int32_t amount, std::int32_t durationMs) override;
    void recordMissionCash(std::int32_t amount) override;
    void recordMissionEnded() override;
    std::int32_t ambientSound() override;
    bool evaluateCondition(std::int32_t index, std::int32_t elapsed) override;
    std::int32_t conditionCause(std::int32_t index) override;
    void drawCondition(std::int32_t index) override;
    void deleteCondition(std::int32_t index) override;
    std::array<std::int32_t, 2> screenDimensions() override;
    void drawRectangle(std::uint8_t alpha, std::int32_t width, std::int32_t height) override;

    // ---- state views
    // The IMissionCondition objects of Mission +0xc4, in registration order: the list the Script VM's
    // ScriptManager::missionRegisterCondition / missionClearConditions sites register into
    // (RetailMissionHooks::conditions, K37).
    RetailMissionConditions &conditions() { return conditionList; }
    // IMissionCondition::draw's presentations: beginConditionDraw before Mission::draw, then what the
    // drawn conditions present (timer, warning text; OG-264: the spy gauge is the bound RetailHud's). For tests and logs:
    // the conditions write their texts into the MenuManager in evaluate and in their destructor (OG-753), as the original.
    void beginConditionDraw() { slots.beginDraw(); }
    const RetailMissionConditionUpdate &drawnConditions() const { return slots.drawn(); }
    // Mission +0x78 introSprite (null before the first Mission::start) and +0x20 introAnimation.
    const RetailSprite *introSprite() const { return sprite.get(); }
    const std::string &introSpriteName() const { return spriteName; }
    const RetailAnimObject &introAnimationObject() const { return animation; }
    // ScriptManager +0x18: checkScreenPress's stored result (nothing else of K30 writes it).
    bool lastScreenPress() const { return screenPress; }
    // The overlay draws since the last take (Mission::draw's rectangles and intro frames).
    std::vector<RetailMissionOverlayDraw> takeDraws();

  private:
    // OG-753: MenuManager, StringManager and the Player as the conditions call them. The MenuManager keeps the pointer of a
    // text (+0x10c), so the last text of the two slots stays here (the original leaves a pointer into evaluate's stack).
    struct ConditionWorld final : RetailMissionConditionWorld {
        explicit ConditionWorld(RetailWorldMissionOwners &owners) : o(owners) {}
        void setMenuText(std::int32_t slot, const std::string *text) override;
        bool menuText(std::int32_t slot) override;
        std::string gameString(std::int32_t id) override;
        void clearPhotoTargets() override;
        RetailWorldMissionOwners &o;
        std::array<std::unique_ptr<std::string>, 2> texts; // slots 15 and 16
    };

    RetailWorldMissionOwners o;
    ConditionWorld conditionWorld{o};
    RetailMissionConditions conditionList;
    RetailMissionConditionSlots slots{conditionList};
    std::unique_ptr<RetailSprite> sprite; // Mission +0x78
    std::string spriteName;
    RetailAnimObject animation;           // Mission +0x20 (AnimObject() 0x349375: Reset, +0x24 = 0.5f)
    bool screenPress = false;             // ScriptManager +0x18
    std::vector<RetailMissionOverlayDraw> draws;
};
