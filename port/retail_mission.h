#pragma once

#include "game_assets.h"
#include "script_program.h"
#include "retail_player_object_word.h"
#include "retail_save.h"
#include "retail_side_mission.h"
#include "retail_vehicle_explosion.h"
#include "retail_wanted.h"

#include <array>
#include <map>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

enum class RetailScriptState { locked, frozen, active, waitingForChild };
class RetailMissionConditions;
class RetailFactions;
class RetailDriveWellVehicle;
class RetailSpyGaugeHud; // retail_hud.h: CHudManager +152 SpyGauge calls (OG-242)
struct SaveBlock;

struct RetailEscapePositions {
    std::array<float, 3> player;
    std::array<float, 3> target;
};

bool retailEscapeReached(const RetailEscapePositions& positions, float distanceCm);

// Retail level-object facts the Script VM reads, decoded from the *_gameplay.gmap records by
// buildRetailScriptObjectIndex (retail_events.h). Built once per loaded game.
struct RetailScriptCheckpointFields {
    int32_t radius = 0;          // Checkpoint +84 = record unknown88 (Checkpoint::Load 0x2f7601)
    int32_t minimumWanted = 0;   // Checkpoint +88 = record unknown84
    int32_t maximumWanted = 0;   // Checkpoint +92 = record unknown80
    bool stopsPlayer = false;    // Checkpoint +96 = record unknown92
};
struct RetailScriptObjectRecord {
    int32_t tag = -1;            // record type (GameObjectBasic::type)
    int32_t metatype = -1;       // GetMetatypeFromName(name) 0x315a41
    uint32_t flags = 0;          // GameObjectBasic flags: LevelObject +4 as LevelObject::Load stores it (OG-293)
    std::array<float, 3> position{}; // GameObjectBasic position (cm), as LevelObject::Load stores it
    std::optional<RetailScriptCheckpointFields> checkpoint; // tags 6 and 13
};
struct RetailScriptObjectIndex {
    std::map<std::string, RetailScriptObjectRecord, std::less<>> objects; // first record of each name
    std::array<int32_t, 256> category{}; // LevelObject::s_type: first data.type per metatype (Load 0x316fed)
    const RetailScriptObjectRecord* find(std::string_view name) const
    {
        const auto it = objects.find(name);
        return it == objects.end() ? nullptr : &it->second;
    }
};

// Mission message and objective text state (Mission.cpp, all `matched`): message 0x336345,
// objective 0x3363bd, getLastObjectiveText 0x335c35. `hud` is the request Mission::message hands
// to CHudManager::message172 (Message::setMessage(int, int, eText) 0x329189); drawing that box is
// the HUD manager (OG-123), which reads this state.
struct RetailMissionTextState {
    int32_t currentMessage = -1;   // Mission::currentMessage (setTextToPrint)
    int32_t unknown8 = 0;          // Mission message timers (3000 ms while a message shows)
    int32_t unknown12 = 0;
    int32_t lastObjectiveText = -1; // Mission::lastObjectiveText
    struct HudMessage {
        int32_t textId = -1;        // Message::unknown80; -1 hides the box
        int32_t durationMs = 0;
        int32_t slot = 9;           // MenuManager::eText 9
    } hud;
    uint32_t hudRequests = 0;       // Message::setMessage calls
    // OG-119: Message::clearMessage(bool) 0x328e7d calls of Mission::start/update/idle.
    uint32_t hudClears = 0;
    bool hudClearAnimation = false; // the argument of the last clearMessage
};

// PlayerTest fields the Script VM stores (SCRIPT_VM.md lists every original reader).
struct RetailPlayerScriptState {
    // OG-255: the Vehicle* / LevelObject* words (identities, retail_player_object_word.h).
    RetailPlayerObjectWord nearVehicle;   // PlayerTest +312 (unknown312)
    RetailPlayerObjectWord moveToTarget;  // PlayerTest +368 (unknown368)
};

struct RetailPlayer;
class RetailPlayerHost;

// OG-293: the LevelObject state of an object the native playback holds without a RetailLevelObject
// (a fight opponent, a chase vehicle and its driver, a level Marker), as WaitEscape (101,
// Script::executeCommand 0x33a0a2) reads it. Each field is the native playback's own state of that
// original field.
struct RetailPlaybackObject {
    bool enabled = false;              // LevelObject::isEnabled 0x31683c (+4 & 1)
    std::optional<bool> inVehicle;     // Character +0xec bit 0x400 (initInVehicle); nullopt: not a Character
    std::string vehicle;               // Character::getVehicle (vt+0xbc); empty is NULL
    std::optional<bool> dead;          // vt+0x54 isDead; nullopt: the playback has no native answer
    bool highlightVisible = false;     // LevelObject +0x14 non-NULL and its ISceneNode::isVisible (vt+0x48)
};

struct RetailTravelHooks {
    std::function<void(std::string_view, bool)> setActive;
    std::function<std::string_view()> occupiedVehicle;
    std::function<void(std::string_view, bool)> trackVehicle;
    // OG-115 world queries for the Script VM.
    const RetailScriptObjectIndex* objects = nullptr;
    // LevelObject::GetPosition of an object the native playback moves (player, vehicles, NPCs);
    // nullopt for an object the playback does not simulate.
    std::function<std::optional<std::array<float, 3>>(std::string_view)> objectPosition;
    // PlayerTest +372 car state without a native PlayerTest: 0 on foot, 5 seated; nullopt during a
    // door transition. Unused when `playerCar` is set.
    std::function<std::optional<int32_t>()> playerCarState;
    // OG-140: the one PlayerTest's car-interaction state machine (retail_player.h) and the host of
    // its callees. When set, +372 reads/stores, stopDriving and finishedStopDriving reach it.
    RetailPlayer* playerCar = nullptr;
    RetailPlayerHost* playerCarHost = nullptr;
    // OG-140: Vehicle +901 (explosion finished, set by RetailVehicle::postExplosion 0x30a2ad) of a
    // genuine RetailVehicle; nullopt when the named vehicle is not a RetailVehicle instance.
    std::function<std::optional<bool>(std::string_view)> vehicleExplosionFinished;
    std::function<void(std::string_view)> stopObject;  // LevelObject::Stop / PlayerTest::Stop 0x301a3d
    // OG-174: LevelObject::isEnabled 0x31683d (flags & 1) of a checkpoint whose marker setActive drives,
    // read from the same native state setActive writes; nullopt for an object it does not own.
    std::function<std::optional<bool>(std::string_view)> checkpointEnabled;
    std::function<bool(std::string_view)> shopTriggered; // Shop::triggered 0x305ccd
    // OG-404: Shop::trigger 0x305e29 of the named shop (WaitCheckpoint's first run, addAi(source, true)).
    std::function<void(std::string_view, bool)> shopTrigger;
    RetailMissionTextState* missionText = nullptr;  // the one Mission's message/objective state
    RetailPlayerScriptState* player = nullptr;      // the one PlayerTest's +312/+368
    // OG-255: the object word (identity) of the LevelObject a script object name names, for the +312 /
    // +368 stores; unset, those stores are unbound.
    std::function<RetailPlayerObjectWord(std::string_view)> playerObjectWord;
    std::function<bool(std::string_view)> vehicleExploding; // Vehicle +421 (set by Vehicle::explode 0x3130a1)
    // OG-166: the genuine Vehicle object behind a script vehicle name, for the MissionConditionDriveWell
    // of Script opcode 72 (RetailDriveWellVehicleOf<RetailVehicle>); null when the named vehicle is not
    // a RetailVehicle instance. The object must outlive the Mission condition slot that reads it.
    // OG-175: also opcode 86 DriveBad's Vehicle reads (getHealth, +511 load/store, +506..509, +648); production
    // binds it over CityRender::driveWellVehicles (vulkan.cpp bindRetailScriptWorld, cityScriptRetailVehicle).
    std::function<RetailDriveWellVehicle*(std::string_view)> driveWellVehicle;
    // OG-181: Factions::s_factions, the ONE application RetailFactions (production: CityRender's).
    // The Script VM's Factions::setFactionAsEnemy 0x002fbfcd (ActorAttack 29 on the Player,
    // 0x0033c8e0) writes it; unset, that call is unbound (SCRIPT_VM.md "Factions (OG-181)").
    RetailFactions* factions = nullptr;
    // NPC +424 of the named NPC (NPC::Load's record word 88, rewritten by AttackAsGood 44 = 1 and
    // AttackAsBad 45 = 2); unset, every NPC +424 read is unbound.
    std::function<int32_t(std::string_view)> npcFaction;
    // OG-293: the playback objects WaitEscape (101) reads and marks. `playbackObject` is nullopt for an
    // object the playback does not hold; `playbackShowHighlight` is LevelObject::showHighlight 0x316d09
    // (icon 0 / -1) and `playbackDisplayOnMinimap` ScriptManager::displayOnMinimap 0x33e975 (+4 bit 0x20
    // and the MiniMap tracking) on such an object. Unset, those calls are unbound.
    std::function<std::optional<RetailPlaybackObject>(std::string_view)> playbackObject;
    std::function<void(std::string_view, int32_t)> playbackShowHighlight;
    std::function<void(std::string_view, bool)> playbackDisplayOnMinimap;
    // OG-646: MoveTo (24) of the Player, what 0x33b270..0x33b318 / 0x33baf6..0x33bb50 reach for him. `objectFront`:
    // LevelObject::GetFront (vt+0x3c) of the target, nullopt for an object without a native answer. The next two are
    // Character::setTurnDirection 0x2f2119 and Character::startTurn 0x2f1781 on him. `movePlayer`:
    // ScriptManager::moveObject 0x33f0f9(Player, the named object). Unset, those calls are unbound.
    std::function<std::optional<std::array<float, 3>>(std::string_view)> objectFront;
    std::function<void(const std::array<float, 3>&)> playerSetTurnDirection;
    std::function<void(float)> playerStartTurn;
    std::function<void(std::string_view)> movePlayer;
};

// OG-646: the Transformation objects (record types 6, 10 and 13) of the level data by name, the first record of each name
// (GameObjectManager's lookup, as RetailScriptObjectIndex): each as the MoveTo(Player) placement cityTeleportTarget reads
// (position, authored rotation in degrees, and the GetMatID / GetTriID words Transformation::Load 0x30785d stored).
using RetailScriptTransformations = std::map<std::string, CityCinematicPlacement, std::less<>>;
RetailScriptTransformations loadRetailScriptTransformations(const CityAssets& city);

// OG-500: the one binding of a checkpoint whose native marker is its LevelObject +4 bit 0. `setActive` is the enable /
// disable a WaitCheckpoint(Car) (64 / 105) makes (LevelObject::enable 0x316f55: +4 |= 3; LevelObject::disable
// 0x316e81: bit 0 cleared at 0x316eaa..0x316eae): it sets `marker` to clock() or resets it. `checkpointEnabled` is
// LevelObject::isEnabled 0x31683d (+4 & 1) read back from the same marker, which WaitCheckpointCar's not-in-car
// branch tests each frame after its disable (0x33a8fe, case 105 on a metatype 23 checkpoint). `missing` names a
// setActive of another object as a logic error; nullptr ignores it (sites whose programs have no other WaitCheckpoint
// source). checkpointEnabled answers only for `checkpoint`. `checkpoint` and `marker` must outlive the hooks.
void bindRetailCheckpointMarker(RetailTravelHooks& travel, std::string_view checkpoint, std::optional<double>& marker,
                                std::function<double()> clock, const char* missing);

enum class RetailCinematicPhase {
    gameplay, enteringMission, mission, leavingMission, enteringStartup, startup, leavingStartup
};

// OG-121: the one wanted-level owner. It holds the ported WantedLevelManager (retail_wanted.h) and
// drives it with the original calls; its blink phases are the manager's +76 (start), +77 (no-contact
// timer) and +78 (blinking) flags. Every callee goes to the bound RetailWantedHost (WANTED.md); before
// bindHost a call throws (OG-219 removed the NativeHost fallback; OG-240: the session binds the
// boundary's wantedWorld(), the K32 RetailWorldWantedHost, vulkan.cpp binds CityWantedHost).
class RetailWantedState {
public:
    // Script opcode 96 SetWantedLevel: clamp 0..5, store +8, _processWantedLevel.
    void setLevel(int32_t value);
    // The native world's pursuing-cop count, delivered as the EvNPC (16, category 3) state 18
    // (arrived) and 19 (removed) events the original cops raise, one per cop. OG-524: only the stand-in
    // cops' (the cop cars): the count moves +72 by its own change since the last call, so the 18 / 19 that
    // the AIManager cops raise themselves (a SpawnPoint cop's NPC::_detect) stay counted.
    void setPursuers(unsigned count);
    // WantedLevelManager::update; true when the decay dropped the level.
    bool update(double deltaMs);
    void resetWantedLevel() { manager_.resetWantedLevel(host()); } // 0x342f7d
    // OG-162: an EventManager delivery of EvPlayer (22), EvNPC (16) or EvNPCVehicle (19).
    void onEvent(const RetailWantedEvent& event) { manager_.onEvent(event, host()); } // 0x343141
    int32_t level() const { return manager_.level; }
    bool beingPursued() const { return manager_.copCount > 0; }
    bool escaping() const { return manager_.blinking; }

    RetailWantedLevelManager& manager() { return manager_; }
    const RetailWantedLevelManager& manager() const { return manager_; }
    RetailWantedHost& host()
    {
        if (!external) throw std::logic_error("unbound host: WantedLevelManager callee before RetailWantedState::bindHost");
        return *external;
    }
    // Production binding: the real EventManager, WantedMeter, ScriptManager, MenuManager,
    // PlayerTest and AchievementManager.
    void bindHost(RetailWantedHost* host) { external = host; }

private:
    RetailWantedLevelManager manager_;
    RetailWantedHost* external = nullptr;
    unsigned standInPursuers_ = 0; // OG-524: the count the last setPursuers delivered
};

// Values supplied by the native world, never a view of an original ARM object.
struct RetailScriptObjectMotion {
    int32_t category; // LevelObject::s_type[objectType], not getSpawnType().
    // PlayerTest +240, category-1 object +236, or category-5 NPC state +356.
    uint32_t flags;
    float speed; // The result of virtual GetSpeed(), used only by categories 2 and 3.
    bool player;

    bool stopped() const;
};

class RetailMission;
class RetailMissionHost;

struct RetailMissionHooks {
    RetailMissionConditions* conditions = nullptr;
    std::function<void(uint32_t)> showObjective;
    std::function<void()> finishMission;
    std::function<RetailCinematicPhase()> cinematicPhase;
    std::function<void(RetailCinematicPhase, bool)> setCinematicPhase;
    std::function<void(const CityScriptCamera&)> selectCamera;
    std::function<void(uint8_t)> setFadeOpacity;
    std::function<void(int32_t)> selectCinematicAnimation;
    std::function<void(const CityScriptActorPlacement&)> placeActor;
    // The native world owns movement, path/AI state, and completion flags. Destination
    // commands skipped by the script use placeActor instead; path commands still run.
    std::function<void(const CityScriptActorMovement&)> actorMove;
    std::function<void(const CityScriptActorAnimation&)> animateActor;
    std::function<int32_t()> missionState;
    std::function<void(uint32_t, int32_t)> startMission;
    std::function<void(const CityScriptDialogue&)> showDialogue;
    std::function<bool()> dialogueComplete;
    std::function<void()> clearDialogue;
    // OG-491: the Dialog (56, 0x33ad44) callees, for a run that presents the line itself (CityRender's failure
    // cutscene scripts). When `menuText` is set, setText(slot, id, layout) of every id (-1 included) goes to it instead
    // of clearDialogue, and the other Dialog callees go to their hooks (unset: unbound, as before).
    std::function<int32_t(int32_t)> menuTextId;                      // MenuManager::getTextId 0x2e3f31
    std::function<void(int32_t, int32_t, int32_t*)> menuText;        // MenuManager::setText(eText, int, int*) 0x2e564d
    std::function<void(bool)> dialogArrow;                           // MenuManager::show / hideDialogArrow 0x2e41cd / 0x2e41a9
    std::function<int32_t()> dialogBottomLimit;                      // MenuManager +416
    std::function<std::array<int32_t, 2>()> screenDimensions;        // Application::GetScreenDimensions 0x2d483d
    std::function<void(int32_t)> dialogCharacterAnimation;           // cinematicCharacterAnimation SetAnim 0x3493d9
    std::function<bool()> screenPressed;                             // ScriptManager +24 (checkScreenPress 0x33f4c9)
    std::function<void(int32_t)> limitHudWeapon;
    std::function<int32_t()> weaponManagerLimit;
    std::function<void(std::string_view)> explodeVehicle;
    std::function<bool(std::string_view)> actorKilled;
    std::function<void(std::string_view)> clearKilledTarget;
    std::function<bool(std::string_view)> actorLocked;
    std::function<void(std::string_view, bool)> markLockTarget;
    std::function<void(const CityActorAttack&)> actorAttack;
    std::function<void(std::string_view, bool)> disableActor;
    std::function<void(std::string_view, bool)> setShopUnlocked;
    std::function<bool()> tutorialsEnabled;
    std::function<void(const CityScriptTutorial&)> showTutorial;
    std::function<bool(const CityScriptTutorial&)> blockingTutorial;
    std::function<void()> hideTutorial;
    std::function<void(int32_t)> blinkHud;
    std::function<void()> recordChapterEnd;
    std::function<void(std::string_view, bool)> setFightSide;
    // OG-423: opcode 46 0x33ac02 (fused): GameObjectManager::GetFirst(0) and, for every NPC (s_type 5) of
    // faction (+424) 2 or 1, setNextAnimation(-1, 1, 0, 0, 0) (vt+0x98) and NPC::attackTarget(NULL) 0x2fe339.
    std::function<void()> factionsAttack;
    std::function<void(std::string_view)> tagKillTarget;
    std::function<int32_t()> wantedLevel;
    std::function<RetailScriptObjectMotion(std::string_view)> objectMotion;
    // MenuManager::getDepth 0x002e465d of the in-game menu stack. Scripts only push the
    // Tutorial state there (other in-game menus pause the ScriptManager), so hideTutorial
    // is the native MenuManager::popTo("Tutorial") when the depth is positive.
    std::function<int32_t()> menuDepth;
    // CControlManager::isLocked 0x0032d1e9 of the native input routing. CControlManager::lock/
    // unlock calls are accepted only when the native state already matches.
    std::function<bool()> controlsLocked;
    // PlayerTest flags240 bit 0x8000 (scripted walk/run in progress). Cinematic end commands
    // clear it; they are accepted only when it is already clear natively.
    std::function<bool()> playerScriptedMovement;
    // OG-119: the one Mission (retail_mission_lifecycle.h) and the host of its callees. When both
    // are set, the ScriptManager mission wrappers (missionStart/Over/Fail/Idle, message,
    // missionObjective, getState, getLastObjectiveText, Mission::update and the fade-out flag)
    // run the ported Mission; startMission/finishMission/showObjective then only present it.
    RetailMission* mission = nullptr;
    RetailMissionHost* missionHost = nullptr;
    // OG-166: where a MissionConditionDriveWell registered in this call prints evaluate's penalty log
    // (printf of retailDriveWellLog); empty prints to stdout. The slot keeps a copy.
    std::function<void(int32_t kind, double value)> driveWellLog;
    // OG-121: the one wanted-level owner. When set, the Script VM's WantedLevelManager calls
    // (+8 load/store, _processWantedLevel, store/reset/lock/unlock/restore) reach its manager and
    // `wantedLevel` is not used.
    RetailWantedState* wanted = nullptr;
};

class RetailScriptVm;
class RetailScriptHost;

// Original ScriptManager/Mission/CameraManager/SoundManager fields whose callee is a pure
// store and that no other native system owns. RetailScriptExecution keeps them so the frame
// loop can read them; they are never consulted to steer the VM.
struct RetailScriptWorldFields {
    bool missionSkipFade = false;       // Mission +skipFade (skipFadeOut 0x0033e82d / resumeFadeOut)
    bool touchScreenInputs = true;      // CameraManager::touchScreenInputs (setTouchScreenInputs)
    bool soundUnknown140 = false;       // SoundManager +140
    bool cutsceneSkipped = false;       // ScriptManager::cutsceneSkipped (skipCutscene 0x0033d3f1)
};

// The mission script runtime. Every command is interpreted by RetailScriptVm (one
// interpreter); this class adapts the per-call native hooks into RetailScriptHost
// (RetailMissionScriptHost in retail_mission.cpp). A host method without a genuine native
// backend throws RetailScriptError "unbound host: <original callee>" (SCRIPT_VM.md lists them).
class RetailScriptExecution {
public:
    explicit RetailScriptExecution(CityScriptProgram program);
    ~RetailScriptExecution();
    RetailScriptExecution(RetailScriptExecution&&) noexcept;
    RetailScriptExecution& operator=(RetailScriptExecution&&) noexcept;
    RetailScriptState state(uint32_t id) const;
    const RetailScriptVm& vm() const { return *machine; }
    // OG-198: the ScriptManager state the world hosts write (ScriptManager::taggedKilled 0x0033cfed).
    RetailScriptVm& vm() { return *machine; }
    const RetailScriptWorldFields& worldFields() const { return fields; }
    // OG-327: ScriptManager +0x4d cutsceneSkipped for ScriptManager::setState 0x33f1ed (State3 / State6 read and clear).
    RetailScriptWorldFields& worldFields() { return fields; }
    // OG-473: a pushed GSBlockingTutorial pauses this execution (ScriptManager::pause from its ctor) until the
    // blockingTutorial hook reports it popped. False inside the hook's push call (opcode 112's own call).
    bool blockingTutorialPending() const { return blockingTutorial.has_value(); }
    // Returns the loop's +0x5c count (opcode-4 scripts started); throws for a startScript outside
    // the loaded scripts.
    int32_t reset(int32_t playerContext, bool restoringSave, std::optional<uint32_t> startScript = {},
                  const RetailTravelHooks* travel = nullptr);
    // OG-702: reset, unlock, unlockFrozenScripts and freezeRunningScripts run on the VM's owner when it has one (a world
    // session's K33 facade, which reads PlayerTest::GetPlayer() +428 itself: playerContext is then unused). tick,
    // execute and a reset with hooks throw for such a VM.
    void unlock(uint32_t id, int32_t context, int32_t playerContext);
    void unlockFrozenScripts(int32_t playerContext);
    // OG-190: ScriptManager::freezeRunningScripts(except, context) 0x33e9c1 (RetailScriptVm::
    // freezeRunningScripts) with Script::setState and the AnyContext target reading
    // PlayerTest::GetPlayer() +428 = playerContext.
    void freezeRunningScripts(std::optional<uint32_t> except, int32_t context, int32_t playerContext);
    // ScriptManager::update 0x0033f511 script loop. `dispatch` is retained for source
    // compatibility and is never called: the VM interprets every opcode. A true
    // skipBlockingCommands is ScriptManager::skipCutscene 0x0033d3f1 (it acts only in a
    // cinematic and stays in effect until the cinematic leaves through state 3 or 6).
    void tick(int32_t elapsedMs, int32_t playerContext,
              const std::function<bool(const CityScriptCommand&, int32_t)>& dispatch,
              const std::function<void()>& refreshEvents,
              const std::function<void()>& saveGame, bool skipBlockingCommands = false,
              const RetailTravelHooks* travel = nullptr,
              const std::function<void(const CityAudioCue&)>& playAudio = {},
              const RetailMissionHooks* mission = nullptr);
    void execute(uint32_t id, int32_t elapsedMs, int32_t playerContext,
                 const std::function<bool(const CityScriptCommand&, int32_t)>& dispatch,
                 const std::function<void()>& refreshEvents,
                 const std::function<void()>& saveGame, bool skipBlockingCommands = false,
                 const RetailTravelHooks* travel = nullptr,
                 const std::function<void(const CityAudioCue&)>& playAudio = {},
                 const RetailMissionHooks* mission = nullptr);
    // OG-720: ScriptManager::update's failure branch for CityRender's failure scenes (scripts 90 and 91), the body
    // RetailScriptManager::update runs: rewindRunningScripts 0x33ec05 of these scripts, Mission::idle included (`mission`'s
    // Mission), the end of the older of two failure scenes (OG-711) and of the children that wait for a child
    // themselves (OG-747). `failureFlags` is the s_failure the update found.
    void rewindRunningScripts(int32_t failureFlags, int32_t playerContext, const RetailTravelHooks* travel,
                              const RetailMissionHooks* mission);

private:
    friend class RetailMissionScriptHost;
    struct Call {
        int32_t playerContext = 0;
        const RetailTravelHooks* travel = nullptr;
        const RetailMissionHooks* mission = nullptr;
        const std::function<void(const CityAudioCue&)>* playAudio = nullptr;
        const std::function<void()>* refreshEvents = nullptr;
        const std::function<void()>* saveGame = nullptr;
    };
    template <class F> void withHost(const Call& call, F&& body);
    void skipCutscene(RetailScriptHost& host);
    void pollTaggedKills(const RetailMissionHooks* mission);
    bool resumeBlockingTutorial(const RetailMissionHooks* mission);
    void reportFade(const RetailMissionHooks* mission);

    CityScriptProgram program;
    std::unique_ptr<RetailScriptVm> machine;
    RetailScriptWorldFields fields;
    // Native object names behind RetailScriptObject handles (handle = index + 1).
    std::vector<std::string> objectNames;
    std::vector<std::string> activeCheckpoints, trackedVehicles, taggedTargets;
    std::optional<CityScriptTutorial> blockingTutorial; // GSBlockingTutorial pause
    std::optional<std::string> pendingSceneCamera;
    std::optional<int32_t> pendingTutorialTitle, pendingTutorialText;
    int32_t reportedFade = -999;
    std::optional<uint32_t> executing;
    // (script, command index) of the fused command whose native hook already ran.
    std::optional<std::pair<uint32_t, int32_t>> fusedCommand;
};

// OG-183: Continue on the CityRender start (SAVES.md "Continue (OG-183)"). ScriptManager::loadGame(false) 0x33ef25
// is retailScriptManagerLoadGame, the same loadGame / resetGame 0x33ed95 / SaveGame::LoadAndApply
// 0x34425d code the world session's RetailSessionHost::loadGame runs. Here its ScriptManager is
// `scripts` (findScript 0x33d021: id < +8, a negative id throws; the resetGame Script loop; Script::
// setState(2, context) 0x33922d reading the model's player context), and LoadAndApply's other callees
// go to a RetailSavedStateTarget (state, below). The CityRender start has no PlayerTest, GameObjectManager,
// WantedLevelManager, Mission or AchievementManager for resetGame's stores into them: each such call
// is recorded in cityCalls, in call order, with its original callee. The CityRender state holds their
// reset values: Continue builds a fresh CityRender (its wanted state at 0) and restoreOpeningCheckpoint
// (vulkan.cpp) starts a fresh CityPlayback (full health, unarmed, idle) and resets the Shop +0x68;
// requireCheckpointResetState (below, OG-474) checks each recorded call against that state.
// resetGame's stores into the saved fields (cash 0, the active context's armor 0 and the seven
// tutorial / cutscene flags cleared) return those RetailSavedState fields to unset, the reset value.
struct RetailCheckpointGame {
    RetailSavedState state;           // what LoadAndApply restored after the reset
    bool loaded = false;              // SaveGame::LoadAndApply's result (false: loadGame's resetGame(false, -1) ran)
    int32_t unknown92 = 0;            // ScriptManager +0x5c after loadGame
    std::vector<std::string> cityCalls;
};
RetailCheckpointGame retailCheckpointLoadGame(const SaveBytes& file, RetailScriptExecution& scripts);
// Continue's load of the Windows checkpoint: nullopt when OpenGangstar.sav is absent; otherwise
// retailCheckpointLoadGame over a ScriptManager of `program` (the loaded allscripts.gmap). OG-474: when
// SaveGame::LoadAndApply returns false (an empty file, or a block cut short: retailLoadAndApply) the result
// has loaded == false and Continue is the New Game loadGame's resetGame(false, -1) 0x33ef74 makes. A loaded
// save is checked by requireWindowsCheckpointState. The file is never decoded by the save codec here, so
// anything LoadAndApply accepts (a trailing partial block, another version word) loads as in the original.
std::optional<RetailCheckpointGame> loadWindowsCheckpointGame(const ResourceFileSystem& files,
                                                              const CityScriptProgram& program);
// OG-591: one Shop's lock as the original keeps it, apart from any script's stage. CityRender's weaponShopUnlocked is
// script 18's stage (the entrance marker, routeIntroRunning, the stage label); the Shop's own lock is this.
// - The lock is LevelObject +4 bit 0: Shop::unlocked 0x305cc5 (+4 & 1) and LevelObject::isEnabled 0x31683d read it.
//   Shop::lock 0x306341 is MiniMap::deregisterForMapTracking, then LevelObject::disable (vt+0x78 0x316e81: +4 &=
//   0xfffffbfc on an enabled object). Shop::unlock 0x3060dd sets it again on either branch (a squared camera distance
//   above 1e8, i.e. 100 m: +4 |= 1 and GameObjectManager::Add(shop, 1); otherwise Checkpoint::enable vt+0x74, +4 |= 3),
//   then MiniMap::registerForMapTracking.
// - ScriptManager::resetGame 0x33ed95 locks every list-0 Shop (s_type 13: Shop::lock at 0x33edc8). New Game and
//   Continue both run it. After LevelObject::Load stores the record's flags, Shop::Load 0x305d81 neither locks nor
//   unlocks the shop.
// - A script records the shop in its action map (Script::setScriptObjectAction 0x33999d). LockShop 76 sets 8 (Shop::lock
//   0x33a6dc, set 0x33a6e6). UnlockShop 77 sets 16 (Shop::unlock 0x33a6be, set 0x33a6c8). WaitCheckpoint 64 / 105 on a
//   Shop source sets 16 on every run (Shop::unlock 0x33b7ec, set 0x33b7f6). No unsetScriptObjectAction call clears 8 or
//   16, so 77 and 64 leave 8 set.
// - Script::rewind 0x3399f1 walks the action map only for a script that is not ended (isEnded 0x339a06, beq
//   0x339a0c). The shop statement is "bit 8: Shop::unlock (0x339a80 / 0x339b24), else bit 16: Shop::lock (0x339a84 /
//   0x339bca)". clearScriptObjectAction 0x339a10 then drops the map, whether or not the script ended.
// Script 18 is the only script that touches the weapon shop (CheckpointShopWeapon_santamonica00): 141 LockShop,
// 144 UnlockShop, 146 WaitCheckpoint. A rewind before 141 leaves the shop as resetGame left it (locked). A rewind at or
// after 141 unlocks it.
// Only the +4 bit 0 and the action map are modelled. Shop::lock / unlock's MiniMap register / deregister and
// Shop::unlock's GameObjectManager list move are out of scope: CityRender has no Shop LevelObject. Scripts run by
// RetailScriptVm on the world session already port all of this: the commands and Script::rewind in
// retail_script_vm.cpp, and RetailShopObject::lock / RetailWorldScriptObjects::shopUnlock. Use those there, not this
// class.
class RetailShopLock {
public:
    bool unlocked() const { return enabled; } // Shop::unlocked 0x305cc5
    void lock() { enabled = false; }          // Shop::lock 0x306341
    void unlock() { enabled = true; }         // Shop::unlock 0x3060dd
    void resetGame() { lock(); }              // ScriptManager::resetGame 0x33ed95: Shop::lock 0x33edc8
    // `script` runs `opcode` on this shop: LockShop 76, UnlockShop 77 or WaitCheckpoint 64 / 105 (a Shop source).
    // Each calls Shop::lock or Shop::unlock, then records the action bit in the script's action map. Any other
    // opcode throws.
    void scriptCommand(uint32_t script, int32_t opcode);
    // Script::rewind 0x3399f1's shop statement for `script`'s entry, then clearScriptObjectAction 0x339a10.
    void rewind(uint32_t script, bool ended);
    // The action bits `script` recorded for this shop (0: no entry).
    int32_t actions(uint32_t script) const;

private:
    bool enabled = false; // LevelObject +4 bit 0
    std::map<uint32_t, int32_t> scriptActions;
};
// OG-474: the CityRender state after restoreOpeningCheckpoint (vulkan.cpp) that the recorded cityCalls rely on.
struct RetailCheckpointCityState {
    int32_t missionState = 0;      // Mission +28 (Mission::getState 0x335c99)
    int32_t missionId = -1;        // Mission +4
    int32_t missionConditions = 0; // Mission +228
    bool shopUnlocked = false;     // CityRender::weaponShopUnlocked (script 18's stage, not RetailShopLock: OG-591)
    bool shopLockUnlocked = false; // OG-611: CityRender::weaponShopLock.unlocked() (the Shop's LevelObject +4 bit 0)
    bool shopTriggered = false;    // the weapon shop's Shop +0x68
    bool shopOpen = false;         // GSWeaponShopMenu shown
    int32_t playerHealth = 0;      // PlayerTest +0xe0 (CityPlayback::playerHealth)
    int32_t playerMaxHealth = 0;   // getMaxHealth (CityPlayback::playerMaxHealth)
    int32_t wantedLevel = 0;       // WantedLevelManager +8
    bool wantedPursuit = false;    // pursuing cops
    bool playerOnFoot = false;     // a player pose, out of any car (the move_idle pose)
    // AchievementManager stats 24 / 49 and achievements 0..5; nullopt when no catalogue is loaded.
    std::optional<std::array<int32_t, 2>> missionStats;
    std::optional<std::array<bool, 6>> missionAchievements;
};
// OG-474: the production check after Continue's restoreOpeningCheckpoint. game.cityCalls must be loadGame's
// calls in the original order (move_idle, then resetGame(true, -1)'s), and the CityRender state must hold each
// call's reset value, with the restored save's blocks applied on top: no running mission (Mission::idle), the
// weapon shop's Shop locked after every handoff (Shop::lock; OG-611) and not entered, its script 18 stage passed only
// after a handoff past script 18, full health, Fists alone and no weapon the save unlocks (switchWeapon(true)),
// wanted level 0 and no pursuit, stats 24 / 49 and achievements 0..5 as the save leaves them (resetNumMissionStat).
// Throws std::logic_error naming the call otherwise, and for a recorded call it has no check for.
void requireCheckpointResetState(const RetailCheckpointGame& game, const RetailCheckpointCityState& city);
// OG-476: Continue over a Windows checkpoint SaveGame::LoadAndApply refused (game.loaded false). In the original the
// blocks read before the short read stay applied, and loadGame's resetGame(false, -1) 0x33ef74 resets only what it
// stores, so the New Game keeps the rest. The CityRender New Game models the stats and achievements alone
// (RetailAchievementState::applyLoadGameFallback); this lists, one line each, every kept value it cannot hold, for
// Continue to print: the other context's ammo (block 3; lockAllWeapons 0x3319a1 zeroes the active context's),
// weapons other than Fists left unlocked or holding a clip (block 2), the respawned position (block 4), a context
// other than 0 (block 12), the weapon limit (block 13), PlayerTest +0x17f (block 14), an armor of the other context
// (block 17), and stat 28's bits of the locked weapon types. Empty when nothing was kept. Throws on a loaded game.
std::vector<std::string> retailCheckpointFallbackUnmodelled(const RetailCheckpointGame& game);

// World callees of ScriptManager::update 0x0033f511 outside the Script VM, in source order.
// Every method names its original callee; there are no defaults.
class RetailScriptManagerHost {
public:
    virtual ~RetailScriptManagerHost() = default;
    virtual int32_t vehicleNameAnimation() = 0;          // vehicleNameAnimation->animation
    virtual bool vehicleNameAnimationOver() = 0;         // AnimObject::IsAnimOver
    virtual void updateVehicleNameAnimation(int32_t elapsed) = 0; // AnimObject::Update
    virtual void setVehicleNameAnimation(int32_t animation) = 0;  // AnimObject::SetAnim(int)
    virtual void setText(int32_t slot, int32_t textId) = 0;       // MenuManager::setText(eText, int, 0)
    virtual int32_t textId(int32_t slot) = 0;                     // MenuManager::getTextId
    virtual std::optional<int32_t> playerVehicleNameText() = 0;   // PlayerTest::getVehicle() +424, if any
    virtual int32_t cinematicState() = 0;                         // ScriptManager +16
    virtual void setInCutscene() = 0;                             // bIsInCutscene = true
    virtual void updateSkipButton() = 0;                          // skipButton->update(0.0)
    virtual bool skipButtonTouched() = 0;   // getTouchIDInitiatedInRegion(skip region) != -1
    virtual void checkScreenPress() = 0;                          // ScriptManager::checkScreenPress 0x0033f4c9
    virtual void setBarsAnimation(int32_t animation) = 0;         // cinematicBars->SetAnim(id, 0)
    virtual int32_t barsAnimation() = 0;                          // cinematicBars->animation
    virtual bool barsAnimationOver() = 0;                         // cinematicBars->IsAnimOver
    virtual void updateBars(int32_t elapsed) = 0;                 // cinematicBars->Update
    virtual void setManagerState(int32_t state) = 0;              // ScriptManager::setState 0x0033f1ed
    virtual uint32_t playerFlags() = 0;                           // PlayerTest flags240
    virtual bool playerUnknown424() = 0;                          // PlayerTest unknown424 byte
    virtual int32_t missionState() = 0;                           // Mission::getState 0x00335c99
    // s_failure handling: setState(0), popAll(false), Mission::idle, camera shake 0,
    // setText(2,-1), hideDialogArrow, character SetAnim(-1), pushState<GSFailure>.
    virtual void enterFailure() = 0;
    virtual void missionUpdate(int32_t elapsed) = 0;              // Mission::update 0x003365f1
    virtual bool hasNewCompletedAchievements() = 0;               // AchievementManager
    virtual void showNextAchievement() = 0;  // pop, SetAchievement, widget 10 Show/UpdateLocalization, sound 217
    virtual void hideAchievement() = 0;                           // widget 10 Hide(true)
    virtual bool tutorialsEnabled() = 0;                          // ScriptManager +78
    virtual int32_t menuDepth() = 0;                              // MenuManager::getDepth
    virtual bool hudMessageDisplayed() = 0;                       // CHudManager::isAnyMessageDisplayed
    virtual bool playerFlag383() = 0;                             // PlayerTest flag383
    virtual bool hudWeaponVisible() = 0;                          // CHudManager::isWeaponVisible
    // setTutorialIds(0x3074, 0x3075), push("Tutorial"), CHudManager::blink(6), flag383 = true.
    virtual void showWeaponTutorial() = 0;
    virtual int32_t introAnimation() = 0;                         // introAnimation->animation
    virtual bool introAnimationOver() = 0;
    virtual void updateIntroAnimation(int32_t elapsed) = 0;
    virtual bool updateRevive(int32_t elapsed) = 0;   // revive && revive->update(); true deletes it
};

// ScriptManager::update 0x33f511's cinematic state switch (0x33f91c..0x33f9a0): the +0x2c cinematicBars AnimObject
// over ScriptManager +16. State 1 sets the Dialog-chosen +88 animation and, once it is over, State2; State 3 the +84
// animation and then State0; 4 -> 5; 6 -> 0; State2 re-selects +88 when another bar animation is set. Then the bars
// update while their animation is not over. One body for RetailScriptManager::update and CityRender's failure
// cutscene run (OG-491). `World` provides cinematicState, setBarsAnimation, barsAnimation, barsAnimationOver,
// updateBars and setManagerState with RetailScriptManagerHost's signatures.
template <class World>
void retailScriptManagerCinematicBarsStep(World& world, int32_t unknown84, int32_t unknown88, int32_t elapsed)
{
    switch (world.cinematicState()) {
    case 1:
        world.setBarsAnimation(unknown88);
        if (world.barsAnimationOver()) world.setManagerState(2);
        break;
    case 3:
        world.setBarsAnimation(unknown84);
        if (world.barsAnimationOver()) world.setManagerState(0);
        break;
    case 4: world.setManagerState(5); break;
    case 6: world.setManagerState(0); break;
    case 2:
        if (world.barsAnimation() != -1 && world.barsAnimation() != unknown88) world.setBarsAnimation(unknown88);
        break;
    default: break;
    }
    if (!world.barsAnimationOver()) world.updateBars(elapsed);
}

// ScriptManager::update 0x0033f511, pause 0x0033d105, resume 0x0033cffd and playerDrives
// 0x0033d141. The script loop is RetailScriptVm::executeRunningScripts (the VM must be bound),
// and the failure path calls RetailScriptVm::rewindRunningScripts.
class RetailScriptManager {
public:
    void update(RetailScriptVm& vm, RetailScriptManagerHost& world, int32_t elapsed);
    void pause(RetailScriptManagerHost& world);
    void resume() { paused = false; }
    // playerDrives(vehicle): vehicleIndex is the vehicle's catalog index, or -1.
    void playerDrives(RetailScriptManagerHost& world, std::optional<int32_t> vehicleIndex, bool inCinematic);
    bool isPaused() const { return paused; }
    int32_t failure() const { return failureFlags; }
    int32_t vehicleNameTimer() const { return nameTimer; }
    int32_t achievementTimer() const { return unknown104; }
    // OG-486: ScriptManager::unload 0x33fcb0's s_failure = 0 (0x33fd60..0x33fd64). Its other static stores
    // (s_fadeIntensity / s_fadeTime = -999, s_me, s_raceTimer, s_raceTimeSeconds = 0) are the Script VM's
    // ManagerState, which goes with the scripts; s_failureTime has no native field.
    void clearFailure() { failureFlags = 0; }
    // OG-757: +0x50 vehicleNameTimer and +0x68 (the achievement widget's time) of the application's ScriptManager, which
    // ScriptManager::unload leaves as they are (RetailScriptManagerKept).
    void restoreTimers(int32_t vehicleName, int32_t achievement) {
        nameTimer = vehicleName;
        unknown104 = achievement;
    }

private:
    bool paused = false;
    int32_t nameTimer = 0;   // vehicleNameTimer
    int32_t unknown104 = 0;  // achievement widget timer
    int32_t failureFlags = 0; // s_failure
};

struct RetailMissionConditionResult {
    bool passes;
    std::optional<int32_t> timerMs;
    bool clearPhotoTargets = false;
};

class RetailBeQuick {
public:
    explicit RetailBeQuick(int32_t durationMs) : remaining(durationMs) {}
    RetailMissionConditionResult evaluate(int32_t elapsedMs, bool cinematic);
    int32_t remainingMs() const { return remaining; } // MissionConditionBeQuick +4 duration

private:
    int32_t remaining;
};

// OG-265: MissionConditionSetUsUpTheBomb (vtable 0x4acee0: D1 0x337ba9, D0 0x337b81, evaluate 0x337b65,
// draw 0x337b59, cause = IMissionCondition::cause 0x336a6d = -1), a MissionConditionBeQuick (+4 duration)
// with the ctor's Vehicle* at +8 (ctor 0x337bc9, Script opcode 74 SetUsUpTheBomb 0x33a6f0):
//   - evaluate: MissionConditionBeQuick::evaluate 0x336af9 (the timer); when it fails, Vehicle::explode
//     0x3130a1 on +8 and false. Every failing evaluate explodes again (the native explode returns at once
//     while the Vehicle is exploding);
//   - draw: MissionConditionBeQuick::draw 0x336a8d (empty);
//   - dtor: ~MissionConditionBeQuick 0x336d85 (MenuManager::setText(15, NULL): the timer text, which the
//     list presents as RetailMissionConditionUpdate::timerMs, as for a BeQuick).
// `explode` is Vehicle::explode on that Vehicle, bound by the owner that resolved the Vehicle* (identity,
// no name lookup: RetailVehicle::explode through the Script VM host's vehicleExplode). An empty one is an
// unbound host and throws at construction.
class RetailSetUsUpTheBomb {
public:
    using Explode = std::function<void()>;
    RetailSetUsUpTheBomb(int32_t durationMs, Explode explode);
    RetailMissionConditionResult evaluate(int32_t elapsedMs, bool cinematic);
    // The BeQuick base alone (RetailMissionConditions::wouldFail's speculative test: no explode).
    RetailBeQuick& beQuick() { return quick; }
    const RetailBeQuick& beQuick() const { return quick; }

private:
    RetailBeQuick quick;
    Explode explodeVehicle;
};

// OG-307 / OG-323 / OG-356: Vehicle::explode 0x003130a1 (RetailStageExplodeHost, retailExplodeStageVehicle) is
// retail_vehicle_explosion.h, shared by RetailVehicle and the CityRender mission car.

class RetailPhotographQuickly {
public:
    explicit RetailPhotographQuickly(int32_t durationMs) : remaining(durationMs) {}
    RetailMissionConditionResult evaluate(int32_t elapsedMs, bool targetPhotographed);
    int32_t remainingMs() const { return remaining; }         // MissionConditionPhotographQuickly +4 duration
    bool wasPhotographed() const { return photographed; }     // MissionConditionPhotographQuickly +8 photographed

private:
    int32_t remaining;
    bool photographed = false;
};

enum class RetailProtectionTarget { character, vehicle };
bool retailProtectionPasses(RetailProtectionTarget kind, bool dead, bool exploded);
// The mission timer text MenuManager text 15 shows: sprintf(char[8], "%02d:%02d:%d", d / 60000,
// (d / 1000) % 60, (d % 1000) / 100) in MissionConditionBeQuick::evaluate 0x336af9 (buffer sp+0x14),
// MissionConditionPhotographQuickly::evaluate 0x3373d1 (sp+0x14) and MissionConditionStayWithin::evaluate
// 0x33820d (sp+0x3c). Each buffer is followed by the stack-guard copy (sp+0x1c / sp+0x1c / sp+0x44), so a
// text of 8 characters or more (d >= retailMissionTimerTextLimitMs: three-digit minutes) overwrites the
// guard and the evaluate ends in __stack_chk_fail 0x1c42e0 (OG-310 oracle). That process abort is an
// explicit throw here. The three evaluates format only d >= 0 (BeQuick / PhotographQuickly test d > 0
// first, StayWithin stores max(0, d)); a negative d is outside the original's domain and throws too.
// OG-321: RetailBeQuick::evaluate (sprintf 0x336b6e), RetailPhotographQuickly::evaluate (sprintf 0x33743c)
// and so RetailSetUsUpTheBomb::evaluate (its `bl` 0x337b68 to BeQuick::evaluate, before Vehicle::explode)
// and RetailStayWithin::evaluate (sprintf 0x338360) call it on the value the original formats; the throw
// comes after the evaluate's own stores, where the original reaches the guard check.
constexpr int32_t retailMissionTimerTextLimitMs = 6000000;
std::string formatRetailMissionTimer(int32_t durationMs);

// OG-321: PlayerTest::GetPlayer 0x300dc9 as MissionConditionStayWithin::evaluate 0x33820d reads it for
// its position. Each method is one original call or load (no caching: the evaluate makes them in order
// and calls getVehicle twice). Implementations throw while GetPlayer is NULL (the evaluate dereferences
// it without a test).
class RetailMissionPlayer {
public:
    virtual ~RetailMissionPlayer() = default;
    virtual uint32_t playerFlags240() = 0;                  // GetPlayer() +0xf0 (0x338236 ldr r3, [r0, r3])
    // (GetPlayer() + 4) vt+0xbc: the Character base's getVehicle, the thunk 0x30121c of
    // PlayerTest::getVehicle 0x301231 (_ZTV10PlayerTest 0x4ab028), != NULL (0x33824a).
    virtual bool playerHasVehicle() = 0;
    // GetPlayer() vt+0x1c PlayerTest::getVehicle 0x301231 (_ZTV10PlayerTest 0x4aaf54), then that
    // Vehicle's vt+0x30 GetPosition (0x33824e..0x338260).
    virtual std::array<float, 3> playerVehiclePosition() = 0;
    virtual std::array<float, 3> playerPosition() = 0;      // (GetPlayer() + 4) vt+0x30 GetPosition (0x338288)
};

// MissionConditionStayWithin::evaluate 0x338232..0x338294: the vehicle's position when PlayerTest +0xf0
// bit 10 (0x400: `lsls r1, r3, #0x15; bpl`) is set and the Character base's getVehicle is not NULL,
// else the Player's. The flag is read first; getVehicle is called only with it set.
std::array<float, 3> retailStayWithinPlayerPosition(RetailMissionPlayer& player);

// OG-646: MissionConditionStayBetween::evaluate 0x337dda..0x337e04: getVehicle's position when it is not NULL, else the
// Player's. Unlike StayWithin it does not test +0xf0 bit 10.
std::array<float, 3> retailStayBetweenPlayerPosition(RetailMissionPlayer& player);

// MissionConditionStayWithin (ctor 0x3381a9, evaluate 0x33820d, dtor setText(15/16, NULL)):
// +8 distanceSquared = (distance / 100) * (distance / 100) (`muls`, int32 wrap), +0xc timer, +0x10 timer
// limit (both 10000), +0x14 the warning text id.
struct RetailStayWithin {
    explicit RetailStayWithin(int32_t distanceCm, int32_t warningTextId);

    bool evaluate(const std::array<float, 3>& position, const std::array<float, 3>& target, int32_t elapsedMs);
    std::optional<int32_t> warningText() const;
    // The timer text 15 this evaluate set (formatRetailMissionTimer of it), or nullopt when it set NULL.
    std::optional<int32_t> timerText() const;
    int32_t remainingMs() const { return timer; } // +0xc

private:
    static constexpr int32_t graceMs = 10000; // +0x10, ctor literal 0x2710
    int32_t radiusSquared;
    int32_t textId;
    int32_t timer = graceMs;
    bool outside = false;
    bool timerShown = false;
};

// MissionConditionStayBetween (ctor 0x337eb4, evaluate 0x337db8, onEvent 0x337d5c, dtor 0x338110):
// +0xc maximum, +0x10 minimum (floats), +0x14 the target-removed byte onEvent sets.
struct RetailStayBetween {
    int32_t maximumCm, minimumCm;
    bool targetRemoved = false;

    // evaluate's gauge value: d = (float)sqrt((double)(dx*dx + dy*dy + dz*dz)) over player - target in
    // single precision; nullopt when the target was removed or d > maximum or d < minimum, else the
    // Gauge::setPercentage argument (d - minimum) / (maximum - minimum).
    std::optional<float> gauge(const std::array<float, 3>& position, const std::array<float, 3>& target) const;
};

// ---- OG-166: MissionConditionDriveWell as a Mission condition slot kind (SIDE_MISSIONS.md) ----

// The Vehicle state MissionConditionDriveWell (ctor 0x337151, evaluate 0x336e11) reads and stores on
// the Vehicle* the ctor received (Script opcode 72: PlayerTest::getVehicle). Its owner is the ported
// Vehicle, RetailVehicle (retail_vehicle.h); RetailDriveWellVehicleOf adapts one.
class RetailDriveWellVehicle {
public:
    virtual ~RetailDriveWellVehicle() = default;
    virtual int32_t health() = 0;                    // Vehicle::getHealth (vt+0x50) 0x307b69: the health field
    virtual uint8_t flags511() = 0;                  // Vehicle +511 (bit 2: a pedestrian was run over)
    virtual void setFlags511(uint8_t value) = 0;     // Vehicle +511 store (evaluate clears bit 2)
    virtual float speedKmh() = 0;                    // Vehicle::GetSpeed (vt+0x58) 0x307ba5
    virtual std::array<bool, 4> wheelContacts() = 0; // Vehicle +506..+509
    virtual float skid() = 0;                        // Vehicle +648
};

// RetailDriveWellVehicle over a RetailVehicle (a template so this header does not pull in the physics
// library). Each read is the RetailVehicle field the original offset names:
//   health        RetailVehicle::tuning().health (the `health` field Vehicle::getHealth 0x307b69 loads)
//   flags511      RetailVehicle::stopFlags() (unknown511; bit 2 is set by a type-5/8 contact, 0x31385c)
//   speedKmh      RetailVehicle::getSpeedKmh() (GetSpeed 0x307ba5)
//   wheelContacts RetailVehicle::wheelContacts() (unknown506..509)
//   skid          RetailVehicle::skid() (skidAmount)
//   setFlags511   RetailVehicle::setStopFlags (the +511 store of evaluate 0x3370b6; OG-219)
//
// OG-472: the lifetime of that Vehicle. MissionConditionDriveWell keeps the raw Vehicle* (ctor 0x337156
// str r1, [r0, #4]) and never refreshes, tests or clears it: evaluate 0x336e1a loads +4 and calls vt+0x50
// with no NULL test, and ~MissionConditionDriveWell 0x337311 / 0x337359 only touches the HUD. That is
// sound in the original because a Vehicle outlives every despawn: Vehicle(int) 0x30a955 is constructed
// only by GameObjectManager::LoadGameObject (0x315760), and GameObjectManager::despawn 0x316579 either
// disables a level car (vt+0x78 Vehicle::disable 0x310fa9 -> LevelObject::disable 0x316e80, which moves it
// to the GameObjectManager's disabled list, GameObjectManager::Add(obj, 2) 0x316eda) or, for a spawned
// car, runs vt+0x1c Vehicle::OnDespawn 0x310e75, SpawnPoint::releaseSpawnObject 0x306568 and
// GameObjectManager::Remove 0x314f15 (vt+8: unlinked, not deleted). Both paths call Vehicle::repair
// (0x311018 / 0x310ea4: +health = getMaxHealth() at 0x30ba6e..0x30ba78) and vt+0x70 Vehicle::Stop
// 0x309ead, which leaves the GetSpeed word +0x3d0, +506..+509, +511 and +648 alone. A disabled Vehicle is
// no longer updated, so the condition goes on reading that object's last state until the Mission clears
// it. The port frees a RetailVehicle where the original keeps its Vehicle: freeze() is that point. The
// adapter copies the state the reads see into itself, applies Vehicle::repair's health for a despawn
// (`repaired`), and from then on reads and stores (the +511 store of evaluate) that copy. A
// RetailVehicle owned by a std::shared_ptr (weak_from_this) is also tracked: a read after it was
// destroyed without freeze() throws instead of reading freed memory.
template <class Vehicle, class = void> struct RetailDriveWellTracksLifetime : std::false_type {};
template <class Vehicle>
struct RetailDriveWellTracksLifetime<Vehicle, std::void_t<decltype(std::declval<Vehicle&>().weak_from_this())>>
    : std::true_type {};

template <class Vehicle> class RetailDriveWellVehicleOf final : public RetailDriveWellVehicle {
public:
    explicit RetailDriveWellVehicleOf(Vehicle& vehicle) : car(&vehicle)
    {
        if constexpr (RetailDriveWellTracksLifetime<Vehicle>::value) {
            owner = vehicle.weak_from_this();
            tracked = !owner.expired();
        }
    }
    int32_t health() override { return car ? live().tuning().health : frozen.health; }
    uint8_t flags511() override { return car ? live().stopFlags() : frozen.flags511; }
    void setFlags511(uint8_t value) override
    {
        if (car) live().setStopFlags(value);
        else frozen.flags511 = value;
    }
    float speedKmh() override { return car ? live().getSpeedKmh() : frozen.speedKmh; }
    std::array<bool, 4> wheelContacts() override { return car ? live().wheelContacts() : frozen.wheelContacts; }
    float skid() override { return car ? live().skid() : frozen.skid; }

    // The Vehicle this adapter reads, or null once frozen.
    const Vehicle* vehicle() const { return car; }
    // A tracked Vehicle destroyed without freeze(): every read throws (see live()).
    bool destroyedUnreleased() const { return car && tracked && owner.expired(); }
    // OG-472: the port is about to destroy the Vehicle (see above). `repaired`: Vehicle::repair's
    // +health = getMaxHealth() of the despawn (Vehicle::disable / OnDespawn). Later calls do nothing.
    void freeze(bool repaired)
    {
        if (!car) return;
        Vehicle& v = live();
        frozen = {repaired ? v.tuning().maxHealth : v.tuning().health, v.stopFlags(), v.getSpeedKmh(),
                  v.wheelContacts(), v.skid()};
        car = nullptr;
    }

private:
    Vehicle& live()
    {
        if (tracked && owner.expired())
            throw std::logic_error("MissionConditionDriveWell 0x00336e11: its Vehicle was destroyed without "
                                   "RetailWorldDriveWellVehicles::release (OG-472).");
        return *car;
    }
    struct Frozen {
        int32_t health = 0;
        uint8_t flags511 = 0;
        float speedKmh = 0;
        std::array<bool, 4> wheelContacts{};
        float skid = 0;
    };
    Vehicle* car;
    std::weak_ptr<const void> owner;
    bool tracked = false;
    Frozen frozen;
};

struct RetailMissionConditionUpdate;

// One MissionConditionDriveWell object of Mission +0xc4: the ported RetailMissionConditionDriveWell
// (retail_side_mission.h) with its RetailDriveWellHost bound to
//   - the Vehicle the ctor received (RetailDriveWellVehicle),
//   - WantedLevelManager +8 = RetailWantedState::level() (read only),
//   - OG-242: the one CHudManager +152 SpyGauge (RetailSpyGaugeHud, retail_hud.h; RetailHud in
//     production): showSpyGauge 0x323841, useDriveWellBGInSpyGauge 0x323831, useSpyBGInSpyGauge 0x323811
//     and Gauge::setPercentage 0x327f91 reach it; the slot keeps no gauge state of its own (the HUD
//     draws the gauge: SpyGauge::draw2d 0x32b961),
//   - printf of evaluate's penalty log (retailDriveWellLog) to stdout, or to `log` when set.
// Copies share the one condition object, as the Mission's pointer does.
class RetailDriveWellSlot {
public:
    using Log = std::function<void(int32_t kind, double value)>;
    // A read of the bound CHudManager +152 SpyGauge (not slot state): every slot bound to one HUD
    // reads the same gauge.
    struct Hud {
        bool shown = false;               // SpyGauge flag 1 (CHudManager::showSpyGauge)
        bool driveWellBackground = false; // SpyGauge::fillFrame == driveWellFrame
        int32_t fillRight = -1;           // Gauge +0x40 (Gauge::setPercentage 0x327f91)
    };
    // new MissionConditionDriveWell(vehicle) 0x337151 with Application::GetHudManager() = `hud`.
    RetailDriveWellSlot(RetailDriveWellVehicle& vehicle, const RetailWantedState& wanted, RetailSpyGaugeHud& hud,
                        Log log = {});
    // IMissionCondition::evaluate (vt+8) = MissionConditionDriveWell::evaluate 0x336e11.
    bool evaluate(int32_t elapsedMs);
    // delete (vt+4) = ~MissionConditionDriveWell 0x337311 (0x337359). Runs once; later calls do nothing.
    void destroy();
    bool destroyed() const;
    Hud hud() const;
    RetailMissionConditionDriveWell::Fields fields() const;
    // OG-486: the Vehicle adapter this condition reads (its ctor's +4 Vehicle*), by identity.
    const RetailDriveWellVehicle& vehicle() const;

private:
    struct State;
    std::shared_ptr<State> state;
};

struct RetailMissionTargetState {
    std::array<float, 3> position;
    bool dead = false;
    bool exploded = false;
    bool photographed = false;
    // OG-685: the target's GetPosition (vt+0x30), when `position` was not read. Only StayBetween (0x337e0e) and StayWithin
    // (0x33826c / 0x3382a0) call it: an NPC far from the Player has no scene to read it from (0x31684d), and ProtectNPC
    // 0x337931, ProtectCar 0x3376b9 and PhotographQuickly 0x3373d1 never ask.
    std::function<std::array<float, 3>()> getPosition;
};

using RetailMissionCondition = std::variant<RetailBeQuick, RetailPhotographQuickly,
                                            RetailStayWithin, RetailStayBetween, RetailProtectionTarget,
                                            RetailDriveWellSlot, RetailSetUsUpTheBomb>;

struct RetailMissionConditionUpdate {
    std::optional<int32_t> failureCause;
    std::optional<int32_t> timerMs;
    std::optional<int32_t> warningText;
    bool clearPhotoTargets = false;
    // OG-264: the spy gauge is not a condition presentation: the conditions drive the one CHudManager
    // +152 SpyGauge (RetailMissionConditions::bindSpyGauge) and the HUD draws it.
};

// OG-694: the EventManager (Application +0x38) as MissionConditionStayBetween reaches it. The condition is the only
// mission condition that is an IEventReceiver (this + 4): its ctor 0x337eb4 attaches it to event 16 (EvNPC, 0x337f06),
// its dtors 0x338094 / 0x338110 detach it, and onEvent 0x337d5c stores +0x14 = 1 for the state 9 (NPC::notifyAttacked
// 0x2fed44) of its target. The world session binds its EventManager (RetailMissionConditions::bindStayBetweenEvents).
struct RetailStayBetweenEvents {
    // attach 0x354860 of a new receiver for the object `target` names now (the ctor's LevelObject*, +8). The receiver
    // stores true in `attacked`, the condition's +0x14. The returned handle is the receiver.
    std::function<std::shared_ptr<void>(std::string_view target, std::shared_ptr<bool> attacked)> attach;
    std::function<void(std::shared_ptr<void> receiver)> detach; // detach 0x35488c
};

using RetailMissionTargetLookup = std::function<std::optional<RetailMissionTargetState>(std::string_view)>;

// OG-753: what the conditions call on MenuManager, StringManager and the Player from their evaluate and their destructor.
struct RetailMissionConditionWorld {
    virtual ~RetailMissionConditionWorld() = default;
    virtual void setMenuText(int32_t slot, const std::string* text) = 0; // setText(slot, text or NULL, NULL) 0x2e51fd
    virtual bool menuText(int32_t slot) = 0;                             // getText(slot) 0x2e3f49 != NULL
    virtual std::string gameString(int32_t id) = 0;                      // StringManager::getString 0x34bb5d
    virtual void clearPhotoTargets() = 0;                                // GetPlayer()->clearPhotoTargets() 0x301061
};
constexpr int32_t retailMissionTimerSlot = 15, retailStayWithinSlot = 16; // MenuManager::eText

class RetailMissionConditions {
public:
    // `target` names the object the condition finds by name at evaluate (ProtectNPC / ProtectCar /
    // StayWithin / StayBetween / PhotographQuickly: required). BeQuick has none; DriveWell (ctor 0x337151
    // stores its Vehicle* at +4) and SetUsUpTheBomb (ctor 0x337bc9: Vehicle* at +8) keep their Vehicle by
    // identity, so their target may be empty (OG-265: opcode 72 passes the player's current car, which can
    // be an unnamed traffic Vehicle).
    // OG-753: `destructor` is what the destructor of the condition does to its target (destroy() runs it once):
    // LevelObject::showHighlight and ScriptManager::displayOnMinimap, which need the object itself.
    bool add(RetailMissionCondition condition, std::string target = {}, int32_t failureCause = -1,
             std::function<void()> destructor = {});
    bool add(const CityMissionConditionCommand& command);
    bool apply(const CityScriptCommand& command);
    void clear();
    void targetRemoved(std::string_view name);
    RetailMissionConditionUpdate update(int32_t elapsedMs, bool cinematic, const std::array<float, 3>& playerPosition,
        const RetailMissionTargetLookup& findTarget);

    // OG-147: one condition object of Mission +0xc4 (slot = registration order). evaluate is the
    // condition's IMissionCondition::evaluate (vt+8): the same per-condition test update() applies,
    // writing what the condition presents (timer, warning; the spy gauge is the bound HUD's) into
    // `presentation`, and without update()'s clear-on-failure (Mission::fail deletes the conditions itself).
    size_t size() const { return conditions.size(); }
    bool evaluate(size_t slot, int32_t elapsedMs, bool cinematic, const std::array<float, 3>& playerPosition,
                  const RetailMissionTargetLookup& findTarget, RetailMissionConditionUpdate& presentation);
    int32_t cause(size_t slot) const; // IMissionCondition::cause (vt+0x10): the registered failure cause
    bool isStayWithin(size_t slot) const; // OG-646: the conditions Frame::stayWithinPosition is for
    // delete conditions[slot] (vt+4): the condition's destructor (OG-166: ~MissionConditionDriveWell
    // hides the spy gauge); the entry stays until the list is cleared. clear() destroys every entry first.
    void destroy(size_t slot);
    // OG-166: the DriveWell object of a slot, or null for another kind.
    const RetailDriveWellSlot* driveWell(size_t slot) const;

    // OG-264: a speculative evaluate of every condition (in order, as update() evaluates them, with no
    // elapsed time) that changes nothing: the conditions' copies are evaluated, a StayBetween only tests
    // its range (no Gauge::setPercentage) and no CHudManager call is made. Returns the failure cause of
    // the first condition that would fail, or nullopt. A MissionConditionDriveWell slot throws: its
    // evaluate mutates the one shared condition object and the gauge. OG-265: a SetUsUpTheBomb copy
    // tests its BeQuick timer only (no Vehicle::explode).
    std::optional<int32_t> wouldFail(bool cinematic, const std::array<float, 3>& playerPosition,
                                     const RetailMissionTargetLookup& findTarget) const;

    // OG-242 / OG-264: Application::GetInstance()->GetHudManager() as the condition objects reach it: the
    // one CHudManager +152 SpyGauge (RetailHud in production and in the world session). Bound:
    //   - MissionConditionStayBetween: ctor 0x337eb4 useSpyBGInSpyGauge 0x323811 and showSpyGauge(true)
    //     0x323841 when added (before the capacity test: the original constructs a ninth condition too),
    //     evaluate 0x337db8's Gauge::setPercentage 0x327f91 on a passing evaluate, and dtor 0x338110 (D0
    //     0x338094) showSpyGauge(false) on destroy;
    //   - MissionConditionProtectCar (RetailProtectionTarget::vehicle): ctor 0x337718
    //     useDriveBadBGInSpyGauge 0x323821 when added (before the capacity test), and dtor 0x3378dc (D0
    //     0x3378a0) useSpyBGInSpyGauge 0x323811 on destroy (its evaluate 0x3376b8 and draw 0x3376e0 make
    //     no HUD call);
    //   - the Script VM's MissionConditionDriveWell (opcode 72) and its DriveBad action HUD calls
    //     (RetailMissionHooks::conditions) reach the same HUD.
    // Unbound, adding a StayBetween or a ProtectCar, evaluating a StayBetween, opcode 72 and the Script
    // VM spy-gauge calls throw "unbound host: CHudManager ..." (nothing is registered). Copies share the
    // binding: speculative evaluates use wouldFail, never a copy's update().
    // The list does not know the target objects: the marks of the constructors (StayBetween 0x337f0e showHighlight(0),
    // StayWithin 0x3381d8 displayOnMinimap and 0x3381e0 showHighlight(1)) are made where the condition is created
    // (RetailWorldScriptFlow::missionRegisterCondition), those of the destructors by add's `destructor` (OG-753). The
    // type-16 event the receiver handles (onEvent 0x337d5c) reaches the list through bindStayBetweenEvents (OG-694) or,
    // where no EventManager is bound (CityRender), through targetRemoved, called by the event's owner.
    void bindSpyGauge(RetailSpyGaugeHud* hud) { spyGauge = hud; }
    RetailSpyGaugeHud* spyGaugeHud() const { return spyGauge; }

    // OG-694: a StayBetween added while bound is attached to event 16 for its lifetime (add .. destroy). A
    // ninth condition, which the original constructs, attaches and never registers, is not attached: only
    // its own +0x14 could change. Copies of the list share the receiver, as they share a DriveWell.
    void bindStayBetweenEvents(RetailStayBetweenEvents* events) { stayBetweenEvents = events; }

    // OG-753: bound (the world session), evaluate(slot) and destroy make the MenuManager and Player calls of the
    // conditions at their place. Unbound (CityRender), the caller presents what evaluate returns.
    void bindWorld(RetailMissionConditionWorld* world) { conditionWorld = world; }

    // OG-321: PlayerTest::GetPlayer as MissionConditionStayWithin::evaluate 0x33820d reads it. Bound, a
    // StayWithin evaluates retailStayWithinPlayerPosition(player) (the driven Vehicle's position when
    // +0xf0 bit 10 and getVehicle) and not the caller's playerPosition. The production world session's
    // mission host binds its Player (RetailWorldMissionHost: RetailPlayerObject flags240 / getVehicle ->
    // K06/K20 RetailCharacterVehicle::getPosition). Unbound, the caller's playerPosition is the position
    // (the city playback's frame: vulkan.cpp cityMissionConditionFrame / CityPlayback::missionConditionFrame.
    // OG-646: those frames run the same retailStayWithinPlayerPosition into Frame::stayWithinPosition).
    // OG-646: bound, a StayBetween evaluates retailStayBetweenPlayerPosition(player) likewise.
    void bindPlayer(RetailMissionPlayer* player) { missionPlayer = player; }
    RetailMissionPlayer* boundPlayer() const { return missionPlayer; }

private:
    struct Entry {
        RetailMissionCondition condition;
        std::string target;
        int32_t failureCause;
        bool deleted = false; // its destructor ran (destroy)
        std::shared_ptr<bool> attacked{};  // OG-694: StayBetween +0x14, written by its receiver
        std::shared_ptr<void> receiver{};  // OG-694: StayBetween this + 4, attached to event 16
        std::function<void()> destructor{}; // OG-753
    };
    // `speculative` (wouldFail): a StayBetween makes no Gauge::setPercentage and a DriveWell throws.
    bool evaluateEntry(Entry& entry, int32_t elapsedMs, bool cinematic, const std::array<float, 3>& playerPosition,
                       const RetailMissionTargetLookup& findTarget, RetailMissionConditionUpdate& result,
                       bool speculative = false) const;
    Entry& entry(size_t slot);
    void present(const Entry& entry, bool passes, const RetailMissionConditionUpdate& shown);
    RetailSpyGaugeHud& boundSpyGauge(const char* callee) const; // throws "unbound host" when unbound
    std::vector<Entry> conditions;
    RetailSpyGaugeHud* spyGauge = nullptr;
    RetailMissionConditionWorld* conditionWorld = nullptr;
    RetailMissionPlayer* missionPlayer = nullptr;
    RetailStayBetweenEvents* stayBetweenEvents = nullptr;
};

// OG-147: the adapter from RetailMissionConditions to the per-slot IMissionCondition calls of
// RetailMissionHost (Mission::update state 4 evaluate/cause, Mission::draw's condition loop,
// Mission::clearConditions' deletes). Slot i is the i-th registered condition, which is the
// RetailMissionConditions entry i because ScriptManager::missionRegisterCondition fills the next
// Mission slot and the list in the same order. setFrame supplies the world values the condition
// objects read themselves in the original (cinematic flag, player position, targets).
class RetailMissionConditionSlots {
public:
    explicit RetailMissionConditionSlots(RetailMissionConditions& conditions) : list(conditions) {}
    struct Frame {
        bool cinematic = false;
        std::array<float, 3> playerPosition{};
        RetailMissionTargetLookup findTarget;
        // OG-646: what a StayWithin measures from when it differs from playerPosition's reads: StayWithin tests PlayerTest
        // +0xf0 bit 10 before getVehicle (retailStayWithinPlayerPosition), StayBetween does not
        // (retailStayBetweenPlayerPosition). nullopt: playerPosition.
        std::optional<std::array<float, 3>> stayWithinPosition;
    };
    void setFrame(Frame value) { frame = std::move(value); }
    bool evaluate(int32_t slot, int32_t elapsedMs); // IMissionCondition::evaluate (vt+8)
    int32_t cause(int32_t slot) const;              // IMissionCondition::cause (vt+0x10)
    // IMissionCondition::draw (vt+0xc): adds what the slot's condition presents (from its last
    // evaluate) to drawn(). beginDraw clears drawn() before Mission::draw's loop.
    void beginDraw() { presented = {}; }
    void draw(int32_t slot);
    const RetailMissionConditionUpdate& drawn() const { return presented; }
    // delete conditions[slot] (vt+4). Mission::clearConditions deletes slots 0..n-1 in order and
    // then sets its count to 0; the list is cleared when the last registered slot is deleted.
    void remove(int32_t slot);

private:
    size_t checked(int32_t slot) const;
    RetailMissionConditions& list;
    Frame frame;
    std::vector<RetailMissionConditionUpdate> last; // per slot, from its last evaluate
    RetailMissionConditionUpdate presented;
    size_t deleted = 0;
};
