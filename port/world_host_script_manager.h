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
//   setManagerState        ScriptManager::setState 0x33f1ed (OG-327): the single native owner of the +0x10
//                          state switch. Its own objects (the +0x2c bars, the +0x48 skip button, bIsInCutscene,
//                          the K11 HUD show / hide, MenuManager::setText) are this host's; the rest are the
//                          RetailWorldScriptManagerSession setState rows (the +0x10 store, +0x4d, the Player,
//                          CameraManager, CControlManager, WantedLevelManager, GS3DStuff::forceDespawn(int)).
//                          OG-650: the State1 / State4 PlayerTest +0x13c last-used-vehicle relocation
//                          0x33f2c0..0x33f48e is retailRelocateLastUsedVehicle over the session's Vehicle,
//                          SpawnPoints and K09 PhysicAttributes (relocateLastUsedVehicle).
//   playerFlags / playerUnknown424 / playerFlag383   PlayerTest +0xf0 (Character movementFlags) / +0x1a8 /
//                          +0x17f bytes of RetailPlayerObject
//   missionState / missionUpdate   Mission::getState 0x335c99 / Mission::update 0x3365f1 on ScriptManager
//                          +0x3c (RetailMission) with the K30 RetailMissionHost
//   enterFailure           the s_failure block 0x33f5ea..0x33f632 (setState(0), MenuManager::popAll,
//                          Mission::idle, s_cameraShakeTimer = 0, setText(2, -1), hideDialogArrow, +0x38
//                          SetAnim(-1), pushState<GSFailure>): forwarded to its single owner, the K31
//                          RetailWorldMissionManagerHost (RetailScriptManagerMissionFlow, OG-266)
//   hasNewCompletedAchievements   AchievementManager::hasNewCompletedAchievements 0x34505d (RetailAchievementState)
//   showNextAchievement / hideAchievement   AchievementManager::popCompletedAchievement 0x345c1d, then the
//                          MenuManager +0x1a4 widgets[10] popup (retailMenuScriptShowAchievement /
//                          retailMenuScriptHideAchievement, OG-401); a MenuManager without its +0xbc MenuFX throws
//   tutorialsEnabled       ScriptManager +0x4e (held here, ctor value 1)
//   menuDepth              MenuManager::getDepth 0x2e465d
//   hudMessageDisplayed    CHudManager::isAnyMessageDisplayed 0x2e7639: Message::isDisplayed 0x328df9 of
//                          +0xb0 (message176), then +0xac (message172), on the K11 RetailHud
//   hudWeaponVisible       CHudManager::isWeaponVisible 0x323635 (K11)
//   showWeaponTutorial     0x33f758..0x33f782 (OG-650): MenuManager::setTutorialIds 0x2e3e8d and push("Tutorial",
//                          true) 0x2e64bd, CHudManager::blink(6) 0x323705 (K11), PlayerTest +0x17f = 1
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

#include <array>
#include <cstddef>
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
class RetailScriptExecution;
class RetailSpawnPoint;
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

// ---- OG-650: ScriptManager::setState 0x33f1ed State1 / State4's PlayerTest +0x13c (last used Vehicle) relocation
// 0x33f2c0..0x33f48e, the one body for every owner of the car and of the SpawnPoints.
//
// The search 0x33f304..0x33f3c4 (Menus::ServiceCarRental::Update 0x2eb1fa..0x2eb2b4 is the same walk): the scene
// octree's root list in order; a root without a SpawnPoint (+8 NULL) or whose group table
// (SpawnPoint::s_metatypesSpawnCst[+0x26]) is not type 11 (a parked car) is skipped; the 3D squared distance from
// `from` is compared only once a point is kept (`best && !(d < bestD)` skips), and SpawnPoint::hasCloseNeighbors
// 0x306d2d is asked only for a point that passes. `Roots`: std::size_t count(), bool parkedCar(i),
// std::array<float, 3> position(i) (the SpawnPoint's +4), bool hasCloseNeighbors(i). None: the original's NULL best.
template <class Roots>
std::optional<std::size_t> retailNearestFreeParkedCarPoint(const Roots &roots, const std::array<float, 3> &from) {
    std::optional<std::size_t> best;
    float bestDistance = 0.0f;
    for (std::size_t i = 0; i < roots.count(); ++i) {
        if (!roots.parkedCar(i)) // 0x33f33c, 0x33f340..0x33f352
            continue;
        const std::array<float, 3> point = roots.position(i);
        const float dx = from[0] - point[0], dy = from[1] - point[1], dz = from[2] - point[2];
        const float distance = dx * dx + dy * dy + dz * dz;
        if (best && !(distance < bestDistance)) // 0x33f3a2..0x33f3ae
            continue;
        if (roots.hasCloseNeighbors(i)) // 0x33f3b2
            continue;
        best = i;
        bestDistance = distance;
    }
    return best;
}

enum class RetailLastUsedVehicleRelocation {
    hidden,          // LevelObject +0x10 NULL or its vt+0x48 isVisible false (0x33f2c0..0x33f2ce)
    driverInMission, // Vehicle +0x2b8 set and Mission::getState() == 4 (0x33f43e..0x33f44e)
    notReleased,     // a non-empty name (+0x1c) without +4 & 0x400 (0x33f434..0x33f43c)
    noFreePoint,     // no point: the original reads +4 of the NULL best (0x33f45a)
    relocated,
};
// The block after the +0x13c NULL test. `World`: bool sceneNodeVisible(), hasDriver(); std::int32_t missionState();
// bool named(), released(); an optional-like nearestFreePoint(); void place(point): pos = the point's +4..+0xc with
// pos.z = PhysicAttributes::GetHeight(car +0x18, pos, 0, false) 0x31ff49, vt+0x48 SetRotation(the point's +0x10),
// vt+0x40 SetPosition(pos) (0x33f454..0x33f48c; no Stop, no PhysicAttributes::Init).
template <class World> RetailLastUsedVehicleRelocation retailRelocateLastUsedVehicle(World &&world) {
    if (!world.sceneNodeVisible())
        return RetailLastUsedVehicleRelocation::hidden;
    if (world.hasDriver() && world.missionState() == 4) // the Mission is read only for a driven car
        return RetailLastUsedVehicleRelocation::driverInMission;
    if (world.named() && !world.released())
        return RetailLastUsedVehicleRelocation::notReleased;
    const auto best = world.nearestFreePoint();
    if (!best)
        return RetailLastUsedVehicleRelocation::noFreePoint;
    world.place(*best);
    return RetailLastUsedVehicleRelocation::relocated;
}

// retailNearestFreeParkedCarPoint over the session's GS3DStuff::getSceneOctTree 0x2dad45 roots and SpawnPoints; NULL
// without a free point. A session without its octree, SpawnPoints or a group's table throws naming `site`.
const RetailSpawnPoint *retailNearestFreeParkedCarPoint(RetailWorldSession &session, const std::array<float, 3> &from,
                                                        const char *site);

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
    virtual void setPlayerFlag383() = 0;                // PlayerTest +0x17f = 1 (strb 0x33f782, OG-650)
    // PlayerTest vt+0x1c getVehicle 0x301231, then the Vehicle's +0x1a8 word; nullopt without a vehicle.
    virtual std::optional<std::int32_t> playerVehicleIndex() = 0;

    // ---- OG-327: the ScriptManager::setState 0x33f1ed callees outside the K29 host's own objects.
    // The ScriptManager::s_playerTest rows dereference it (NULL throws, the original NULL dereference).
    virtual void setCinematicState(std::int32_t state) = 0; // +0x10 store (0x33f218 `str r3, [r2, #0x10]`)
    virtual bool cutsceneSkipped() = 0;                      // +0x4d (ldrb 0x33f3d0)
    virtual void clearCutsceneSkipped() = 0;                 // +0x4d = 0 (strb 0x33f49a)
    virtual void resumeBlockingCommands() = 0;               // ScriptManager::resumeBlockingCommands 0x33d3d1
    // OG-355: the ScriptManager::skipCutscene 0x33d3f1 stores.
    virtual void setCutsceneSkipped() = 0;   // +0x4d = 1 (strb 0x33d418)
    virtual void skipBlockingCommands() = 0; // ScriptManager::skipBlockingCommands 0x33d035 (++ +0x14)
    virtual void setCameraTouchScreenInputs(bool value) = 0; // CameraManager::setTouchScreenInputs 0x331de5
    virtual void cameraUpdateUpVector(float angle) = 0;      // CameraManager::updateUpVector 0x332081
    virtual void lockControls() = 0;                         // CControlManager::lock 0x32d1bd (Application +0x48)
    virtual void unlockControls() = 0;                       // CControlManager::unlock 0x32d445
    virtual void storeWantedLevel() = 0;                     // WantedLevelManager::storeWantedLevel 0x342a5d
    virtual void resetWantedLevel() = 0;                     // WantedLevelManager::resetWantedLevel 0x342f7d
    virtual void lockWantedLevel(std::int32_t level) = 0;    // WantedLevelManager::lock 0x342a71
    virtual void unlockWantedLevel() = 0;                    // WantedLevelManager::unlock 0x342a81
    virtual void restoreWantedLevel() = 0;                   // WantedLevelManager::restoreWantedLevel 0x342f4d
    virtual void playerClearTarget() = 0;                    // PlayerTest::_SetTarget(s_playerTest, 0, false) 0x301261
    virtual void playerGoToIdle() = 0;                       // Character::goToIdle 0x2f1cfd (s_playerTest + 4)
    // s_playerTest + 4 vt+0x98 = Character::setNextAnimation(int, int, bool, bool, bool) 0x2f1f35 (PlayerTest
    // vtable 0x4aaf6c +0x98 = 0x2f1f35): +0xf4 = id unless Character +0xec bit 0x800.
    virtual void playerSetNextAnimation(std::int32_t id) = 0;
    virtual void clearPlayerUnknown377() = 0;                // s_playerTest +0x179 = 0 (strb 0x33f3f0)
    // PlayerTest +0x13c (lastUsedVehicle, 0x33f2b2..0x33f2b8) is set: the relocation block's entry read.
    virtual bool playerHasLastUsedVehicle() = 0;
    // OG-650: retailRelocateLastUsedVehicle on that Vehicle (0x33f2c0..0x33f48e).
    virtual void relocateLastUsedVehicle() = 0;
    // GS3DStuff::forceDespawn(int type) 0x2dc395: every GameObjectManager list-0 object (GetFirst(0) 0x314ff5,
    // then the despawn's returned next or +0xc) with +4 & 0x490 and LevelObject::s_type[+0x24] == type, other
    // than GetPlayer()'s +0x170 / +0x138 / +0x13c objects, is GameObjectManager::despawn 0x316579'd.
    virtual void forceDespawn(std::int32_t type) = 0;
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
    void setPlayerFlag383() override;
    std::optional<std::int32_t> playerVehicleIndex() override;
    void setCinematicState(std::int32_t state) override;
    bool cutsceneSkipped() override;
    void clearCutsceneSkipped() override;
    void resumeBlockingCommands() override;
    void setCutsceneSkipped() override;
    void skipBlockingCommands() override;
    void setCameraTouchScreenInputs(bool value) override;
    void cameraUpdateUpVector(float angle) override;
    void lockControls() override;
    void unlockControls() override;
    void storeWantedLevel() override;
    void resetWantedLevel() override;
    void lockWantedLevel(std::int32_t level) override;
    void unlockWantedLevel() override;
    void restoreWantedLevel() override;
    void playerClearTarget() override;
    void playerGoToIdle() override;
    void playerSetNextAnimation(std::int32_t id) override;
    void clearPlayerUnknown377() override;
    bool playerHasLastUsedVehicle() override;
    void relocateLastUsedVehicle() override;
    void forceDespawn(std::int32_t type) override;

  private:
    RetailScriptExecution &scripts(const char *read);
    RetailPlayerObject &scriptPlayer(const char *read);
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
// (0x343c16 stores 1, 0x343c5c stores 0) write it. Its readers (K32 scriptTutorialsArmed, K27 Checkpoint::enable,
// K41 Preferences::SampleAndSave 0x343996, the K29 ScriptManager::update callees) reach it through this view.
struct RetailScriptManagerKept;
class RetailScriptManagerTutorials {
  public:
    virtual ~RetailScriptManagerTutorials() = default;
    virtual bool tutorialsEnabled() = 0;              // the readers' ldrb +0x4e
    virtual void setTutorialsEnabled(bool value) = 0; // the writers' strb +0x4e
    // OG-757: the application's kept words below; NULL for an owner that is not the application's.
    virtual RetailScriptManagerKept *kept() { return nullptr; }
};

// OG-757: the ScriptManager is one object for the application's life, and ScriptManager::unload 0x33fcb0 (the quit to the
// main menu) does not touch its +0x40 Revive, +0x28 intro AnimObject, +0x50 vehicle name timer, +0x68 achievement timer and
// +0x54 / +0x58 (the bars' animations, which a skipped or an open Dialog leaves at those of the high bars): the next game's ScriptManager::update goes on with them. Without the Revive a player who quits while the hospital or police
// bill counts down keeps the weapons that Revive::update 0x338c41 takes at its end. Without +0x68 nothing hides the
// achievement widget (MenuManager's, which lives on as well) that was on screen at the quit. A world session owns these
// natively, so its unload puts them here and the next session takes them (RetailWorldSession). SCRIPT_VM.md "OG-757" lists
// every member.
struct RetailScriptManagerKept {
    struct Revive {
        RetailRevive::Words words;
        RetailAnimObject cashLost, cashRemaining; // +4 / +8
        RetailHudCash cash;                       // +0x18
    };
    std::optional<Revive> revive;       // +0x40
    RetailAnimObject intro;             // +0x28
    std::int32_t vehicleNameTimer = 0;  // +0x50
    std::int32_t achievementTimer = 0;  // +0x68
    std::array<std::int32_t, 2> barAnimations{1, 0}; // +0x54 / +0x58
};

// OG-398: the byte's one owner. ScriptManager::getInstance 0x33d361 is a function-local static (__cxa_guard), first
// constructed by Application::Init 0x2d56b4 (ScriptManager::getInstance()->setup()), before MenuManager::setup
// 0x2d5708: the ctor's 1 has application lifetime, so the main menu's Preferences::SampleAndSave reads it.
// RetailApplication owns it (scriptManagerTutorials()); a world session's K29 RetailWorldScriptManagerHost forwards
// to the application's word (RetailWorldScriptManagerOwners::tutorials).
class RetailScriptManagerTutorialsWord final : public RetailScriptManagerTutorials {
  public:
    bool tutorialsEnabled() override { return value; }
    void setTutorialsEnabled(bool enabled) override { value = enabled; }
    RetailScriptManagerKept *kept() override { return &keptWords; }

  private:
    bool value = true; // +0x4e (ctor 0x33cfc6)
    RetailScriptManagerKept keptWords;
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
    // OG-398: ScriptManager +0x4e's owner (the application's RetailScriptManagerTutorialsWord). NULL (a rig without
    // an application): the host holds its own word, constructed 1 like the ctor.
    RetailScriptManagerTutorials *tutorials = nullptr;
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

    // OG-355: ScriptManager::skipCutscene 0x33d3f1, the skip button's action (COnFootControlHandler::onEvent
    // 0x32edc6, CDrivingControlHandler::onEvent 0x32db3e). A second call in the same cinematic does nothing (+0x4d
    // stays set until setState 3 / 6 clears it).
    void skipCutscene();

    // ---- the setup objects (state views and the other ScriptManager writers' entries)
    const RetailScriptManagerSprites &sprites() const { return setupSprites; }
    RetailAnimObject &introAnimationObject() { return intro; }      // +0x28
    RetailAnimObject &cinematicBars() { return bars; }              // +0x2c
    RetailAnimObject &unknown48Animation() { return unknown48; }    // +0x30
    RetailAnimObject &vehicleNameAnimationObject() { return vehicleName; } // +0x34
    RetailAnimObject &characterAnimation() { return character; }   // +0x38
    RetailVirtualButton &skipButton() { return *skip; }             // +0x48
    // +0x4e (OG-398: the owners' word): its writers (Menus::OptionGameSettings::Notify, Preferences::LoadAndApply
    // block 3); the readers use tutorialsEnabled().
    void setTutorialsEnabled(bool value) override { tutorials.setTutorialsEnabled(value); }

  private:
    RetailMission &mission(const char *read);
    void showSkipButton(); // ScriptManager::showSkipButton 0x33d1b9
    void hideSkipButton(); // ScriptManager::hideSkipButton 0x33d195
    RetailWorldScriptManagerOwners o;
    RetailScriptManagerSprites setupSprites;
    // AnimObject::AnimObject 0x349375 (Reset, +0x24 = 0.5f), SetPosition(0, 0, 0): RetailAnimObject{}.
    RetailAnimObject intro, bars, unknown48, vehicleName, character;
    std::unique_ptr<RetailVirtualButton> skip;
    RetailScriptManagerTutorialsWord ownTutorials; // +0x4e without an application owner (owners.tutorials NULL)
    RetailScriptManagerTutorials &tutorials;       // +0x4e: owners.tutorials, else ownTutorials
};
