#pragma once

// OG-216 (cluster K29, HOST_INVENTORY.md): the production RetailScriptManagerHost, the world callees of
// ScriptManager::update 0x33f511 (RetailScriptManager::update / pause / playerDrives, retail_mission.h)
// outside the Script VM. The ScriptManager objects these callees reach are the ones ScriptManager::setup
// 0x33ea88 builds (Application::Init 0x2d56b8 calls it once): this host owns them, built by its
// constructor in setup's order:
//
//   +0x1c  ASprite("./intro.bsprite")                       RetailScriptManagerSprites::intro
//   +0x28  AnimObject over +0x1c, SetPosition(0, 0, 0)      introAnimation
//   +0x34  AnimObject over CHudManager +0x20 (huds sprite)  vehicleName (setup 0x33ead8, before +0x20)
//   +0x20  ASprite(sWindowWidth > 800 ? "./cinematics_hud.bsprite" : "./cinematics_hud_2.bsprite")
//   +0x24  ASprite("./cinematics_char.bsprite")
//   +0x2c  AnimObject over +0x20 (cinematicBars)            bars
//   +0x30  AnimObject over +0x20 (no K29 callee reads it)   unknown48Animation
//   +0x38  AnimObject over +0x24 (cinematic character)      character
//   +0x48  VirtualButton(+0x20, 1, EvVButton skip 0x12, hand false), then vt+0xc hide   skipButton
//
// The ScriptManager words that other owners hold are read there: +0x10 cinematicState (RetailSessionHost),
// +0x3c Mission (RetailSessionHost::mission), +0x40 Revive (owned by the K31 RetailWorldMissionManagerHost,
// world_host_mission_flow.h: it ports the slot's writer ScriptManager::respawnFromBustedOrDie 0x33e7ed and
// pairs SafeDelete<Revive> with the ~Revive 0x338be9 deletes of the Revive's AnimObjects and Cash; this host
// reaches it through RetailScriptManagerMissionFlow). This host is the single owner of +0x4e (unknown78,
// "tutorials"): the ScriptManager ctor 0x33cfc6 stores 1, Menus::OptionGameSettings::Notify
// (0x2eb036 / 0x2eb062) and Preferences::LoadAndApply block 3 (RetailPreferencesTarget::setScriptFlag4e,
// 0x343c16 / 0x343c5c) write it
// (setTutorialsEnabled is those writers' entry, tutorialsEnabled the readers'). Each method and its native owner:
//
//   vehicleNameAnimation / Over / update / set   +0x34 AnimObject (RetailAnimObject: +0x10, IsAnimOver
//                          0x349445, Update 0x349639 through vt+0, SetAnim(int) 0x3493d9) over the huds sprite
//   setText / textId       MenuManager::setText(eText, int, 0) 0x2e564d / getTextId 0x2e3f31 (RetailMenuManager)
//   playerVehicleNameText  PlayerTest::GetPlayer 0x300dc9 vt+0x1c getVehicle 0x301231, Vehicle +0x1a8
//                          (Vehicle::Load 0x30ff6c: Structs::Car +0x50 = RetailVehicle::Tuning::vehicleIndex)
//                          through the K20 seat view (RetailWorldScriptManagerSession::playerVehicleIndex)
//   cinematicState         ScriptManager +0x10 (RetailSessionHost::cinematicState)
//   setInCutscene          bIsInCutscene 0x4b67b0 = 1
//   updateSkipButton       skipButton vt+8 VirtualButton::update(0.0) 0x32c475 (RetailVirtualButton)
//   skipButtonTouched      Application +0x2c TouchScreen vt+0x38 getTouchIDInitiatedInRegion(skipButton
//                          vt+0x1c HudElement::getTouchRegion 0x3287e1) != -1
//   checkScreenPress       ScriptManager::checkScreenPress 0x33f4c9: the K30 host's screenPressed (it
//                          stores ScriptManager +0x18)
//   setBarsAnimation / barsAnimation / barsAnimationOver / updateBars
//                          +0x2c AnimObject: SetAnim(id, 0) 0x349401, +0x10, IsAnimOver, Update (vt+0)
//   setManagerState        ScriptManager::setState 0x33f1ed: no native owner (throws)
//   playerFlags / playerUnknown424 / playerFlag383   PlayerTest +0xf0 (Character movementFlags) / +0x1a8 /
//                          +0x17f bytes of RetailPlayerObject
//   missionState / missionUpdate   Mission::getState 0x335c99 / Mission::update 0x3365f1 on ScriptManager
//                          +0x3c (RetailMission) with the K30 RetailMissionHost
//   enterFailure           the s_failure block 0x33f5ea..0x33f632 (setState(0), MenuManager::popAll,
//                          Mission::idle, s_cameraShakeTimer = 0, setText(2, -1), hideDialogArrow, +0x38
//                          SetAnim(-1), pushState<GSFailure>): forwarded to its single owner, the K31
//                          RetailWorldMissionManagerHost (RetailScriptManagerMissionFlow, OG-266)
//   hasNewCompletedAchievements   AchievementManager::hasNewCompletedAchievements 0x34505d (RetailAchievementState)
//   showNextAchievement / hideAchievement   MenuManager +0x1a4 widgets[10] (Menus::Achievement) Show /
//                          UpdateLocalization / Hide: no native owner (throws)
//   tutorialsEnabled       ScriptManager +0x4e (held here, ctor value 1)
//   menuDepth              MenuManager::getDepth 0x2e465d
//   hudMessageDisplayed    CHudManager::isAnyMessageDisplayed 0x2e7639: Message::isDisplayed 0x328df9 of
//                          +0xb0 (message176), then +0xac (message172), on the K11 RetailHud
//   hudWeaponVisible       CHudManager::isWeaponVisible 0x323635 (K11)
//   showWeaponTutorial     MenuManager::setTutorialIds 0x2e3e8d first (MenuManager +0x48 / +0x4c have no
//                          native field): throws
//   introAnimation / introAnimationOver / updateIntroAnimation   +0x28 AnimObject over intro.bsprite
//   updateRevive           +0x40 (0x33f680..0x33f69c): forwarded to the slot owner (RetailScriptManagerMissionFlow,
//                          the K31 RetailWorldMissionManagerHost: Revive::update 0x338c41, a true result is
//                          SafeDelete<Revive> 0x33e795)
//
// AnimObject::IsAnimOver on animation -1 (the cinematic bars at rest: every ScriptManager::update in
// state 0 asks) reads ASprite::GetAnimDuration 0x349d81's record -1, the 12 bytes before the animation
// table. In the bsprite layout readRetailSprite checks, the 8-byte parts table directly precedes it, so
// the record's frame count is the int16 at parts[n - 2] +4 (its y). A count <= 0 is duration 0 (not
// over); any other value reads animation frames this port does not reproduce, and throws.
//
// Duplicates: vulkan.cpp CityMissionHost (RetailMissionManagerHost, retail_mission_production.h) runs
// ScriptManager::update's Mission / intro / Revive statements over the city playback with its own
// RetailMissionIntro (the +0x28 AnimObject): a consolidation target for this host. OG-254: the world session
// composes this host (RetailWorldSession::scriptManagerHost) and its +0x4e byte is the one K32, K27 and K41 read. The K31 RetailWorldMissionManagerHost
// (world_host_mission_flow.h) implements the same RetailMissionManagerHost for RetailMissionManager::update
// (playerFlags / playerUnknown424 / intro methods duplicate rows of this host: its intro rows run this
// host's IsAnimOver, retailScriptManagerAnimationOver; enterFailure / updateRevive are K31's and forwarded
// here, OG-266); production should run only RetailScriptManager::update with this host (OG-259 consolidation
// target).

#include "retail_controls.h"
#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_sprite.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class FileSystemBase;
class RetailAchievementState;
class RetailEventManager;
class RetailMenuManager;
class RetailMission;
class RetailMissionHost;
class RetailPlayerObject;
class RetailSpawnSeatVehicles;
class RetailWorldHud;
class RetailWorldSession;
class TouchScreenBase;

// The three ASprites ScriptManager::setup 0x33ea88 loads (new ASprite(name) 0x349ac1, MakeImage(0, 0),
// +0x21 = 0; the image state is the renderer's).
struct RetailScriptManagerSprites {
    RetailSprite intro;          // +0x1c "./intro.bsprite"
    RetailSprite cinematicsHud;  // +0x20 "./cinematics_hud.bsprite" or "./cinematics_hud_2.bsprite"
    RetailSprite cinematicsChar; // +0x24 "./cinematics_char.bsprite"
};
// setup 0x33eafc..0x33eb08: sWindowWidth > 800 selects "./cinematics_hud.bsprite", else "_2".
const char *retailScriptManagerHudSpritePath(std::int32_t windowWidth);
// The setup sprite loads, in setup's order, through the resource files (CResFileManager).
RetailScriptManagerSprites loadRetailScriptManagerSprites(FileSystemBase &files, std::int32_t windowWidth);
// AnimObject::IsAnimOver 0x349445 of a ScriptManager setup AnimObject over its sprite, with the animation -1
// record read described below (`object` names the AnimObject in the throw). The one implementation of the
// K29 rows and of the K31 RetailWorldMissionManagerHost intro rows (OG-266).
bool retailScriptManagerAnimationOver(const RetailAnimObject &animation, const RetailSprite &sprite,
                                      const char *object);

// The session words the ScriptManager::update callees read (K01 / K02). The Player rows are
// PlayerTest::GetPlayer 0x300dc9 reads: implementations throw while GetPlayer is NULL (the original
// dereferences it).
class RetailWorldScriptManagerSession {
  public:
    virtual ~RetailWorldScriptManagerSession() = default;
    virtual std::int32_t cinematicState() = 0;          // ScriptManager +0x10
    virtual RetailMission *mission() = 0;               // ScriptManager +0x3c (getMission 0x33d08d)
    virtual RetailAchievementState &achievements() = 0; // AchievementManager::s_achievementManager (K13)
    virtual std::uint32_t playerFlags240() = 0;         // PlayerTest +0xf0 (Character +0xec movementFlags)
    virtual bool playerByte424() = 0;                   // PlayerTest +0x1a8
    virtual bool playerFlag383() = 0;                   // PlayerTest +0x17f
    // PlayerTest vt+0x1c getVehicle 0x301231, then the Vehicle's +0x1a8 word; nullopt without a vehicle.
    virtual std::optional<std::int32_t> playerVehicleIndex() = 0;
};

// RetailWorldScriptManagerSession over the production RetailWorldSession (host(), player(),
// achievementState()) and the K20 seat view, resolved per call (the session is built after the hosts it
// borrows).
class RetailWorldScriptManagerSessionBinding final : public RetailWorldScriptManagerSession {
  public:
    RetailWorldScriptManagerSessionBinding(std::function<RetailWorldSession &()> session, RetailSpawnSeatVehicles &seats)
        : session(std::move(session)), seats(seats) {}
    std::int32_t cinematicState() override;
    RetailMission *mission() override;
    RetailAchievementState &achievements() override;
    std::uint32_t playerFlags240() override;
    bool playerByte424() override;
    bool playerFlag383() override;
    std::optional<std::int32_t> playerVehicleIndex() override;

  private:
    RetailPlayerObject &player(const char *read);
    std::function<RetailWorldSession &()> session;
    RetailSpawnSeatVehicles &seats; // K20: the Vehicle of the Player's seat
};

// The ScriptManager::update 0x33f511 rows whose single owner is K31 (RetailWorldMissionManagerHost,
// world_host_mission_flow.h):
//   updateRevive  ScriptManager +0x40 Revive: K31 ports its writer respawnFromBustedOrDie 0x33e7ed and its
//                 SafeDelete<Revive> 0x33e795 with the ~Revive 0x338be9 parts. 0x33f680..0x33f69c:
//                 `if (+0x40 && +0x40->update(elapsed)) SafeDelete(+0x40)`; true when the Revive was deleted.
//   enterFailure  the s_failure block 0x33f5ea..0x33f632, ending in StateMachine::pushState<GSFailure>
//                 0x33e775 (OG-266: K31 runs it over the ported GSFailure state).
class RetailScriptManagerMissionFlow {
  public:
    virtual ~RetailScriptManagerMissionFlow() = default;
    virtual bool updateRevive(std::int32_t elapsed) = 0;
    virtual void enterFailure() = 0;
};

// ScriptManager +0x4e (unknown78, "tutorials"), one byte: the ScriptManager ctor 0x33cfc6 stores 1,
// Menus::OptionGameSettings::Notify (0x2eb036 / 0x2eb062) and Preferences::LoadAndApply 0x343a39 block 3
// (0x343c16 stores 1, 0x343c5c stores 0) write it. Its single owner is the K29 RetailWorldScriptManagerHost
// (OG-254); its readers (K32 scriptTutorialsArmed, K27 Checkpoint::enable, K41 Preferences::SampleAndSave
// 0x343996, the K29 ScriptManager::update callees) reach it through this view.
class RetailScriptManagerTutorials {
  public:
    virtual ~RetailScriptManagerTutorials() = default;
    virtual bool tutorialsEnabled() = 0;              // the readers' ldrb +0x4e
    virtual void setTutorialsEnabled(bool value) = 0; // the writers' strb +0x4e
};

// The application, session and other-cluster owners (borrowed; each outlives the host).
struct RetailWorldScriptManagerOwners {
    RetailWorldScriptManagerSession &session; // K01 / K02
    RetailMenuManager &menu;                  // MenuManager::getInstance
    TouchScreenBase &touchScreen;             // Application +0x2c
    RetailEventManager &events;               // Application +0x38 (the skip VirtualButton's events)
    bool &inCutscene;                         // bIsInCutscene 0x4b67b0
    RetailWorldHud &hud;                      // K11: CHudManager (Application +0x4c)
    const RetailSprite &hudSprite;            // CHudManager +0x20 (huds.bsprite / huds_2.bsprite)
    RetailMissionHost &missionHost;           // K30: Mission::update's callees and checkScreenPress
    RetailScriptManagerMissionFlow &missionFlow; // K31: the +0x40 Revive slot and s_failure block owner
};

class RetailWorldScriptManagerHost final : public RetailScriptManagerHost, public RetailScriptManagerTutorials {
  public:
    // ScriptManager::setup 0x33ea88 over the loaded sprites (loadRetailScriptManagerSprites).
    RetailWorldScriptManagerHost(RetailWorldScriptManagerOwners owners, RetailScriptManagerSprites sprites);
    ~RetailWorldScriptManagerHost() override;
    RetailWorldScriptManagerHost(const RetailWorldScriptManagerHost &) = delete;
    RetailWorldScriptManagerHost &operator=(const RetailWorldScriptManagerHost &) = delete;

    std::int32_t vehicleNameAnimation() override;
    bool vehicleNameAnimationOver() override;
    void updateVehicleNameAnimation(std::int32_t elapsed) override;
    void setVehicleNameAnimation(std::int32_t animation) override;
    void setText(std::int32_t slot, std::int32_t textId) override;
    std::int32_t textId(std::int32_t slot) override;
    std::optional<std::int32_t> playerVehicleNameText() override;
    std::int32_t cinematicState() override;
    void setInCutscene() override;
    void updateSkipButton() override;
    bool skipButtonTouched() override;
    void checkScreenPress() override;
    void setBarsAnimation(std::int32_t animation) override;
    std::int32_t barsAnimation() override;
    bool barsAnimationOver() override;
    void updateBars(std::int32_t elapsed) override;
    void setManagerState(std::int32_t state) override;
    std::uint32_t playerFlags() override;
    bool playerUnknown424() override;
    std::int32_t missionState() override;
    void enterFailure() override;
    void missionUpdate(std::int32_t elapsed) override;
    bool hasNewCompletedAchievements() override;
    void showNextAchievement() override;
    void hideAchievement() override;
    bool tutorialsEnabled() override; // also RetailScriptManagerTutorials::tutorialsEnabled
    std::int32_t menuDepth() override;
    bool hudMessageDisplayed() override;
    bool playerFlag383() override;
    bool hudWeaponVisible() override;
    void showWeaponTutorial() override;
    std::int32_t introAnimation() override;
    bool introAnimationOver() override;
    void updateIntroAnimation(std::int32_t elapsed) override;
    bool updateRevive(std::int32_t elapsed) override;

    // ---- the setup objects (state views and the other ScriptManager writers' entries)
    const RetailScriptManagerSprites &sprites() const { return setupSprites; }
    RetailAnimObject &introAnimationObject() { return intro; }      // +0x28
    RetailAnimObject &cinematicBars() { return bars; }              // +0x2c
    RetailAnimObject &unknown48Animation() { return unknown48; }    // +0x30
    RetailAnimObject &vehicleNameAnimationObject() { return vehicleName; } // +0x34
    RetailAnimObject &characterAnimation() { return character; }   // +0x38
    RetailVirtualButton &skipButton() { return *skip; }             // +0x48
    // +0x4e (single owner): its writers (Menus::OptionGameSettings::Notify, Preferences::LoadAndApply block 3);
    // the readers use tutorialsEnabled().
    void setTutorialsEnabled(bool value) override { tutorials = value; }

  private:
    RetailMission &mission(const char *read);
    RetailWorldScriptManagerOwners o;
    RetailScriptManagerSprites setupSprites;
    // AnimObject::AnimObject 0x349375 (Reset, +0x24 = 0.5f), SetPosition(0, 0, 0): RetailAnimObject{}.
    RetailAnimObject intro, bars, unknown48, vehicleName, character;
    std::unique_ptr<RetailVirtualButton> skip;
    bool tutorials = true; // +0x4e (ctor 0x33cfc6)
};
