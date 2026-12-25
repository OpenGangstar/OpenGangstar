#pragma once

// Native port of the original mission Script VM (Script.cpp in the retail
// libsanangeles.so). Interpreter-internal state (command index, Wait/Dialog
// counter, per-command source objects, child/parent links, freeze state, the
// script-object action map and the ScriptManager statics the commands use) is
// owned here. Every world effect goes through RetailScriptHost. SCRIPT_VM.md
// holds the opcode table and the evidence.

#include "script_program.h"
#include "retail_save.h"
#include "retail_script_error.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// An original LevelObject* (or derived Character/NPC/Vehicle/Path/Checkpoint/
// Shop/SceneCamera/PlayerTest). Zero is the null pointer.
using RetailScriptObject = std::uintptr_t;

struct RetailScriptVec3 {
    float x = 0, y = 0, z = 0;
};
struct RetailScriptQuaternion {
    float x = 0, y = 0, z = 0, w = 1;
};

// Mission condition objects constructed by opcodes 69-74, 100 and 117 and handed
// to ScriptManager::missionRegisterCondition 0x0033e869.
struct RetailScriptCondition {
    enum class Kind {
        protectNpc,        // MissionConditionProtectNPC(NPC*, int) 0x00337915
        protectCar,        // MissionConditionProtectCar(Vehicle*, int) 0x00337719
        stayWithin,        // MissionConditionStayWithin(LevelObject*, int, int) 0x003381a9
        driveWell,         // MissionConditionDriveWell(Vehicle*) 0x00337151
        beQuick,           // MissionConditionBeQuick(int) 0x00336a75
        setUsUpTheBomb,    // MissionConditionSetUsUpTheBomb(int, Vehicle*) 0x00337bc9
        stayBetween,       // MissionConditionStayBetween(LevelObject*, float, float) 0x00337eb5
        photographQuickly, // MissionConditionPhotographQuickly(LevelObject*, int) 0x003374b5
    };
    Kind kind;
    RetailScriptObject target = 0;
    int32_t first = 0, second = 0;   // Integer constructor arguments in declaration order.
    float maximum = 0, minimum = 0;  // StayBetween float arguments.
};

// The single explicit world interface. Every method names the original callee
// (or field) the original Script.cpp code reaches. There are no defaults; a
// binder must implement all of them. Virtual LevelObject methods are dispatched
// by the host on the object's dynamic type, as the original vtable call is.
class RetailScriptHost {
public:
    virtual ~RetailScriptHost() = default;

    // ---- object lookup ----
    // PlayerTest::GetPlayer() / ScriptManager::s_playerTest (same object).
    virtual RetailScriptObject player() = 0;
    // GameObjectManager::GetGameObjectByName(const char*, bool) 0x00315069, as
    // reached from ScriptManager::findObject 0x0033ed19 after the "Player"/"Me" tests.
    virtual RetailScriptObject gameObjectByName(const std::string& name, bool respawnDead) = 0;
    // GameObjectManager::GetFirst(0) 0x00314ff5 followed by the LevelObject::next chain (opcode 46).
    virtual std::vector<RetailScriptObject> gameObjects() = 0;
    // LevelObject::s_type[object->getObjectType()] (inline table lookup).
    virtual int32_t objectCategory(RetailScriptObject object) = 0;
    // LevelObject name field (+28), as read by WaitStolen through Vehicle::getName.
    virtual std::optional<std::string> objectName(RetailScriptObject object) = 0;

    // ---- LevelObject ----
    virtual bool isEnabled(RetailScriptObject object) = 0;               // LevelObject::isEnabled 0x0031683d
    virtual void enable(RetailScriptObject object) = 0;                  // virtual LevelObject::enable 0x00316f55
    virtual void disable(RetailScriptObject object) = 0;                 // virtual LevelObject::disable 0x00316e81
    virtual bool isDead(RetailScriptObject object) = 0;                  // virtual LevelObject::isDead 0x002f74f5
    virtual void showHighlight(RetailScriptObject object, int32_t id) = 0; // LevelObject::showHighlight 0x00316d09
    virtual bool isPhotographed(RetailScriptObject object) = 0;          // virtual LevelObject::isPhotographed 0x002f1441
    virtual int32_t metatype(RetailScriptObject object) = 0;             // LevelObject::GetMetatype 0x00316a51
    virtual void stop(RetailScriptObject object) = 0;                    // virtual LevelObject::Stop 0x00316839 (PlayerTest::Stop 0x00301a3d)
    virtual float speed(RetailScriptObject object) = 0;                  // virtual LevelObject::GetSpeed 0x002f1431
    virtual RetailScriptVec3 position(RetailScriptObject object) = 0;    // virtual LevelObject::GetPosition 0x0031684d
    virtual RetailScriptQuaternion rotation(RetailScriptObject object) = 0; // virtual LevelObject::GetRotation 0x00316899
    virtual void setPosition(RetailScriptObject object, const RetailScriptVec3& value) = 0; // virtual SetPosition 0x00316861
    virtual void setRotation(RetailScriptObject object, const RetailScriptQuaternion& value) = 0; // virtual SetRotation(quaternion) 0x00316881
    virtual RetailScriptVec3 front(RetailScriptObject object) = 0;       // virtual LevelObject::GetFront 0x0031782d
    virtual uint16_t materialId(RetailScriptObject object) = 0;          // virtual LevelObject::GetMatID 0x00316831
    virtual uint16_t triangleId(RetailScriptObject object) = 0;          // virtual LevelObject::GetTriID 0x00317825
    // object->getPhysicAttributes()->Init(mat, tri, position): PhysicAttributes::Init 0x003200f9.
    virtual void initPhysics(RetailScriptObject object, uint16_t material, uint16_t triangle,
                             const RetailScriptVec3& position) = 0;
    // LevelObject +20 (+0x14, the highlight node; the scene node is +0x10) is non-null and
    // ISceneNode::isVisible() 0x272881 (opcode 101, 0x33a0cc).
    virtual bool sceneNodeVisible(RetailScriptObject object) = 0;
    virtual uint32_t objectFlags(RetailScriptObject object) = 0;         // LevelObject +4
    virtual void setObjectFlags(RetailScriptObject object, uint32_t flags) = 0; // LevelObject +4
    // virtual setAnimation(const char*, int, bool, bool, bool) 0x002f7505.
    virtual void setAnimation(RetailScriptObject object, const std::string& name, int32_t speed,
                              bool a, bool b, bool c) = 0;
    // virtual setNextAnimation(const char*, int, bool, bool, bool) 0x002f7509.
    virtual void setNextAnimation(RetailScriptObject object, const std::string& name, int32_t speed,
                                  bool a, bool b, bool c) = 0;
    // virtual setNextAnimation(int, int, bool, bool, bool) 0x002f750d.
    virtual void setNextAnimationIndex(RetailScriptObject object, int32_t id, int32_t speed,
                                       bool a, bool b, bool c) = 0;
    // virtual setAnimationSpeedMultiplier(int) 0x002f7501.
    virtual void setAnimationSpeedMultiplier(RetailScriptObject object, int32_t speed) = 0;

    // ---- Character ----
    virtual RetailScriptObject vehicle(RetailScriptObject character) = 0; // Character::getVehicle 0x002f1459
    virtual uint32_t movementFlags(RetailScriptObject character) = 0;      // Character +236 (PlayerTest flags240 at +240)
    virtual void walkToLocation(RetailScriptObject character, const RetailScriptVec3& p) = 0; // 0x002f400d
    virtual void runToLocation(RetailScriptObject character, const RetailScriptVec3& p) = 0;  // 0x002f3fa5
    virtual void setTurnDirection(RetailScriptObject character, const RetailScriptVec3& d) = 0; // 0x002f2119
    virtual void startTurn(RetailScriptObject character, float speed) = 0;                     // 0x002f1781
    virtual void initInVehicle(RetailScriptObject character, RetailScriptObject vehicle) = 0;  // 0x002f48b1
    virtual void goToVehicle(RetailScriptObject character, RetailScriptObject vehicle,
                             bool a, bool b, bool c, bool d) = 0;                               // 0x002f2ed9
    virtual void getOutOfVehicle(RetailScriptObject character, bool a, bool b) = 0;            // 0x002f4ead
    virtual void setFollowTarget(RetailScriptObject character, RetailScriptObject target) = 0; // Character +264
    virtual void setHealth(RetailScriptObject character, int32_t health) = 0;                  // Character +220
    virtual void setTarget(RetailScriptObject character, RetailScriptObject target) = 0;       // virtual Character::SetTarget 0x002f147d

    // ---- NPC ----
    virtual uint32_t npcFlags(RetailScriptObject npc) = 0;                 // NPC +356
    virtual void setNpcFlags(RetailScriptObject npc, uint32_t flags) = 0;  // NPC +356
    virtual int32_t npcFaction(RetailScriptObject npc) = 0;                // NPC +424
    virtual void setNpcFaction(RetailScriptObject npc, int32_t faction) = 0; // NPC +424
    virtual uint32_t npcCategory(RetailScriptObject npc) = 0;              // NPC +428
    virtual void setNpcSearchOrigin(RetailScriptObject npc, const RetailScriptVec3& p) = 0; // NPC +360
    virtual void setNpcChaseVehicle(RetailScriptObject npc, RetailScriptObject vehicle) = 0; // NPC +320
    virtual void npcSetWeapon(RetailScriptObject npc, int32_t weapon) = 0;  // NPC::SetWeapon 0x002fda11
    virtual void npcEquipWeapon(RetailScriptObject npc, bool a, bool b) = 0; // NPC::equipWeapon 0x002fe269
    virtual void npcSetPath(RetailScriptObject npc, RetailScriptObject path) = 0; // NPC::setPathToFollow 0x002fd539
    virtual RetailScriptObject npcPath(RetailScriptObject npc) = 0;          // NPC::getPathToFollow 0x002fd4f9
    virtual int32_t npcWaypoint(RetailScriptObject npc) = 0;                // NPC::getCurrentWaypoint 0x002fd509
    virtual void npcLoopPath(RetailScriptObject npc, bool loop) = 0;        // NPC::loopPathToFollow 0x002fd511
    virtual void npcTagForKill(RetailScriptObject npc, bool tag) = 0;       // NPC::tagForKill 0x002fd661
    virtual void npcAttackTarget(RetailScriptObject npc, RetailScriptObject target) = 0; // NPC::attackTarget 0x002fe339

    // ---- Vehicle ----
    virtual uint32_t vehicleFlags(RetailScriptObject vehicle) = 0;                  // Vehicle +344
    virtual void setVehicleFlags(RetailScriptObject vehicle, uint32_t flags) = 0;   // Vehicle +344
    virtual void setVehicleAiTarget(RetailScriptObject vehicle, RetailScriptObject target) = 0; // Vehicle +140
    virtual float vehicleCruiseSpeed(RetailScriptObject vehicle) = 0;              // Vehicle +188
    virtual void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) = 0; // Vehicle +776
    virtual int32_t vehicleAiState(RetailScriptObject vehicle) = 0;                // Vehicle +240
    virtual bool vehicleExploding(RetailScriptObject vehicle) = 0;                 // Vehicle +421 byte
    virtual bool vehicleExplosionFinished(RetailScriptObject vehicle) = 0;         // Vehicle +901 bool
    virtual uint8_t vehicleEventFlags(RetailScriptObject vehicle) = 0;             // Vehicle +511 byte
    virtual void setVehicleEventFlags(RetailScriptObject vehicle, uint8_t flags) = 0; // Vehicle +511 byte
    virtual std::array<bool, 4> vehicleWheelContacts(RetailScriptObject vehicle) = 0; // Vehicle +506..+509
    virtual float vehicleSkid(RetailScriptObject vehicle) = 0;                     // Vehicle +648
    virtual RetailScriptObject vehiclePath(RetailScriptObject vehicle) = 0;        // Vehicle::getPathToFollow 0x00307f29
    virtual int32_t vehicleWaypoint(RetailScriptObject vehicle) = 0;               // Vehicle::getCurrentWaypoint 0x00307f39
    virtual void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) = 0; // Vehicle::setPathToFollow 0x00307f69
    virtual void vehicleLoopPath(RetailScriptObject vehicle, bool loop) = 0;       // Vehicle::loopPathToFollow 0x00307f41
    virtual void vehicleTagForKill(RetailScriptObject vehicle, bool tag) = 0;      // Vehicle::tagForKill 0x0030a8f5
    virtual void vehicleSetSpeed(RetailScriptObject vehicle) = 0;                  // Vehicle::setSpeed 0x0030bccd
    virtual void vehicleDriveTo(RetailScriptObject vehicle, const RetailScriptVec3& p, bool flag) = 0; // 0x003093f1
    virtual void vehicleExplode(RetailScriptObject vehicle) = 0;                   // Vehicle::explode 0x003130a1
    virtual void vehicleStartDriving(RetailScriptObject vehicle) = 0;              // Vehicle::startDriving 0x00311149
    virtual float vehicleHealth(RetailScriptObject vehicle) = 0;                   // Vehicle::getHealth 0x00307b69

    // ---- Path / Checkpoint / Shop / Lock ----
    virtual int32_t pathSize(RetailScriptObject path) = 0;                 // Path::getSize 0x00300b11
    virtual int32_t checkpointRadius(RetailScriptObject checkpoint) = 0;   // inline Checkpoint::getRadius
    virtual int32_t checkpointMinimumWanted(RetailScriptObject checkpoint) = 0; // Checkpoint +88
    virtual int32_t checkpointMaximumWanted(RetailScriptObject checkpoint) = 0; // Checkpoint +92
    virtual bool checkpointStopsPlayer(RetailScriptObject checkpoint) = 0;      // Checkpoint +96
    virtual void shopLock(RetailScriptObject shop) = 0;                    // Shop::lock 0x00306341
    virtual void shopUnlock(RetailScriptObject shop) = 0;                  // Shop::unlock 0x003060dd
    virtual void shopTrigger(RetailScriptObject shop, bool value) = 0;     // Shop::trigger 0x00305e29
    virtual bool shopTriggered(RetailScriptObject shop) = 0;               // Shop::triggered 0x00305ccd
    virtual RetailScriptObject lockTarget() = 0;                           // Lock::getInstance 0x002fd1cd ->target

    // ---- PlayerTest ----
    virtual uint32_t playerFlags() = 0;                                    // PlayerTest flags240
    virtual void setPlayerFlags(uint32_t flags) = 0;                       // PlayerTest flags240
    virtual int32_t playerContext() = 0;                                   // PlayerTest context/contextWord
    virtual void playerAddPhotoTarget(RetailScriptObject target) = 0;      // PlayerTest::addPhotoTarget 0x00300f49
    virtual void playerAttack(bool flag) = 0;                              // PlayerTest::attack 0x00305a1d
    virtual void setPlayerPendingVehicle(RetailScriptObject vehicle) = 0;  // PlayerTest +312 (unknown312)
    virtual void setPlayerCheckpointObject(RetailScriptObject object) = 0; // PlayerTest +368 (unknown368)
    virtual int32_t playerCarState() = 0;                                  // PlayerTest +372 (unknown372)
    virtual void setPlayerCarState(int32_t state) = 0;                     // PlayerTest +372
    virtual void playerInitDriving(bool flag) = 0;                         // PlayerTest::initDriving 0x00301911
    virtual void playerStopDriving(int32_t carState, bool instant) = 0;    // PlayerTest::stopDriving 0x00304701
    virtual void playerFinishedStopDriving() = 0;                          // PlayerTest::finishedStopDriving 0x00301df9
    virtual void playerSwitchContext(int32_t context, bool flag) = 0;      // PlayerTest::switchContext 0x00301a75
    virtual int32_t playerAmbientSound() = 0;                              // PlayerTest::getAmbientSound 0x00300e0d

    // ---- AI ----
    virtual void aiAddNpc(RetailScriptObject npc, int32_t state) = 0;         // AIManager::addAI(NPC*, StateID) 0x00340455
    virtual void aiAddVehicle(RetailScriptObject vehicle, int32_t state) = 0; // AIManager::addAI(Vehicle*, StateID) 0x00340305
    virtual void aiRemoveNpc(RetailScriptObject npc) = 0;                     // AIManager::removeAI(NPC*) 0x003407e5
    virtual void aiRemoveVehicle(RetailScriptObject vehicle) = 0;             // AIManager::removeAI(Vehicle*) 0x00340671

    // ---- Camera ----
    virtual void setSceneCamera(RetailScriptObject camera) = 0;               // CameraManager::setSceneCamera 0x00331ddd
    virtual void cameraEnterMode(int32_t mode, RetailScriptObject target, float seconds, int32_t flag) = 0; // 0x003322bd
    virtual void setTouchScreenInputs(bool enabled) = 0;                      // CameraManager::setTouchScreenInputs 0x00331de5

    // ---- Menu / HUD / text ----
    // MenuManager::setText(eText, int, int*) 0x002e564d. layout is null when the original passes 0.
    virtual void setTextId(int32_t slot, int32_t textId, int32_t* layout) = 0;
    virtual void setTextString(int32_t slot, const std::string& text) = 0;    // setText(eText, const char*, int*) 0x002e51fd
    virtual int32_t textId(int32_t slot) = 0;                                 // MenuManager::getTextId 0x002e3f31
    virtual void showDialogArrow() = 0;                                       // MenuManager::showDialogArrow 0x002e41cd
    virtual void hideDialogArrow() = 0;                                       // MenuManager::hideDialogArrow 0x002e41a9
    virtual int32_t dialogBottomLimit() = 0;                                  // MenuManager +416
    virtual void setTutorialIds(int32_t title, int32_t text) = 0;             // MenuManager::setTutorialIds 0x002e3e8d
    virtual void menuPopTo(const std::string& state, bool a, bool b) = 0;     // MenuManager::popTo 0x002e6419
    virtual void menuPopAll(bool flag) = 0;                                   // MenuManager::popAll 0x002e6461
    virtual void menuPush(const std::string& state, bool flag) = 0;           // MenuManager::push 0x002e64bd
    virtual int32_t menuDepth() = 0;                                          // MenuManager::getDepth 0x002e465d
    virtual int32_t menuStateDepth(const std::string& state) = 0;             // getState 0x002e4229 -> MenuState::GetDepth 0x002e7351
    virtual void pushBlockingTutorial() = 0;                                  // StateMachine::pushState<GSBlockingTutorial> 0x003391f1
    virtual void screenDimensions(int32_t& width, int32_t& height) = 0;       // Application::GetScreenDimensions 0x002d483d
    virtual void hudLimitToWeapon(int32_t weapon) = 0;                        // CHudManager::limitToWeapon 0x00323cdd
    virtual void hudSwitchWeapon(int32_t weapon) = 0;                         // CHudManager::switchWeapon(int) 0x00323d19
    virtual void hudShowSpyGauge(bool show) = 0;                              // CHudManager::showSpyGauge 0x00323841
    virtual void hudSetSpyGauge(float fraction) = 0;                          // hud->spyGauge Gauge::setPercentage 0x00327f91
    virtual void hudBlink(int32_t element) = 0;                               // CHudManager::blink 0x00323705
    virtual void hudShow() = 0;                                               // CHudManager::show 0x003235b1
    virtual void setIntroAnimation(int32_t animation) = 0;                    // introAnimation AnimObject::SetAnim(int) 0x003493d9
    virtual void setDialogCharacterAnimation(int32_t animation) = 0;          // cinematicCharacterAnimation SetAnim(int) 0x003493d9

    // ---- Weapons / items / factions / achievements / controls ----
    virtual int32_t unlockWeapon(int32_t weapon) = 0;                         // WeaponManager::unlockWeapon 0x00331665
    virtual int32_t weaponLimitedTo(int32_t context) = 0;                     // WeaponManager::getWeaponLimitedTo 0x003311d1
    virtual void placeItem(int32_t item, const RetailScriptVec3& p) = 0;      // Item::place 0x002fc5d1
    virtual void removeAllPlacedItems() = 0;                                  // Item::removeAllPlacedItems 0x002fc425
    virtual void setFactionAsEnemy(int32_t faction) = 0;                      // Factions::setFactionAsEnemy 0x002fbfcd
    virtual void recordEndChapter() = 0;                                      // AchievementManager::recordEndChapter 0x00345a21
    virtual void controlLock() = 0;                                           // CControlManager::lock 0x0032d1bd
    virtual void controlUnlock() = 0;                                         // CControlManager::unlock 0x0032d445
    virtual uint32_t lrand48() = 0;                                           // libc lrand48 (opcode 37)
    // EvNPCDespawn(target) raised through EventManager::raise(const IEvent&) 0x0035494d.
    virtual void raiseNpcDespawn(RetailScriptObject npc) = 0;
    virtual void refreshEvents() = 0;                                         // EventManager::refresh 0x003548d9

    // ---- Sound ----
    virtual void soundStop(int32_t sound, int32_t a, int32_t fadeMs) = 0;     // SoundManager::stop 0x00353375
    // SoundManager +140 store around playEx (the original sets it true, plays, then false).
    virtual void setSoundUnknown140(bool value) = 0;
    virtual void soundPlayEx(int32_t sound, bool loop, float volume, int32_t fadeMs, bool flag,
                             float pitch) = 0;                                // SoundManager::playEx 0x00352b69 (pos and callback null)
    virtual void soundPlayPriority(int32_t sound, bool flag) = 0;             // SoundManager::playPriorityAudio 0x003537cd

    // ---- Wanted level ----
    virtual int32_t wantedLevel() = 0;                                        // WantedLevelManager +8
    virtual void setWantedLevel(int32_t level) = 0;                           // WantedLevelManager +8 store
    virtual void processWantedLevel() = 0;                                    // WantedLevelManager::_processWantedLevel 0x00342e05
    virtual void storeWantedLevel() = 0;                                      // 0x00342a5d
    virtual void resetWantedLevel() = 0;                                      // 0x00342f7d
    virtual void lockWantedLevel(int32_t value) = 0;                          // 0x00342a71
    virtual void unlockWantedLevel() = 0;                                     // 0x00342a81
    virtual void restoreWantedLevel() = 0;                                    // 0x00342f4d

    // ---- Race ----
    virtual int32_t raceState() = 0;                                          // Race::getState 0x0033864d
    virtual void raceReset() = 0;                                             // Race::reset 0x003386c9
    virtual bool raceEvaluate() = 0;                                          // Race::evaluate 0x00338891
    virtual bool racePlayerWinner() = 0;                                      // Race::isPlayerWinner 0x00338639
    virtual void raceReady() = 0;                                             // Race::ready 0x00338651
    virtual void raceGo() = 0;                                                // Race::go 0x00338659
    virtual void raceSetPlayerPath(RetailScriptObject path) = 0;              // Race::setPlayerPath 0x0033875d
    virtual void raceAddOpponent(RetailScriptObject vehicle, RetailScriptObject path, float speed) = 0; // 0x003387f9

    // ---- Mission and ScriptManager world state ----
    virtual int32_t missionState() = 0;                                       // Mission::getState 0x00335c99
    virtual int32_t missionLastObjectiveText() = 0;                           // Mission::getLastObjectiveText 0x00335c35
    virtual void missionUpdate(int32_t elapsed) = 0;                          // Mission::update 0x003365f1 (resumeBlockingCommands)
    virtual void missionIdle() = 0;                                           // ScriptManager::missionIdle 0x0033d2e1 / Mission::idle
    virtual void missionStart(int32_t id, int32_t duration) = 0;              // ScriptManager::missionStart 0x0033e8e9
    virtual void missionObjective(int32_t textId, bool silent) = 0;           // ScriptManager::missionObjective 0x0033e8d5
    virtual void missionMessage(int32_t textId) = 0;                          // ScriptManager::message 0x0033e8c1
    virtual void missionOver() = 0;                                           // ScriptManager::missionOver 0x0033e889
    virtual void missionFail() = 0;                                           // ScriptManager::missionFail 0x0033e8ad
    virtual void missionClearConditions() = 0;                                // ScriptManager::missionClearConditions 0x0033e855
    virtual void missionResumeFadeOut() = 0;                                  // ScriptManager::missionResumeFadeOut 0x0033e819
    virtual void missionSkipFadeOut() = 0;                                    // ScriptManager::missionSkipFadeOut 0x0033e82d
    virtual void missionRegisterCondition(const RetailScriptCondition& condition) = 0; // 0x0033e869
    virtual int32_t cinematicState() = 0;                                     // ScriptManager +16 (cinematicState)
    virtual void setManagerState(int32_t state) = 0;                          // ScriptManager::setState 0x0033f1ed
    virtual bool tutorialsEnabled() = 0;                                      // ScriptManager +78 (unknown78)
    virtual bool screenPressed() = 0;                                         // ScriptManager +24 (checkScreenPress result)
    virtual void moveObject(RetailScriptObject object, RetailScriptObject target) = 0; // ScriptManager::moveObject 0x0033f0f9
    virtual void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) = 0; // 0x0033e975
    virtual void saveGame() = 0;                                              // ScriptManager::saveGame 0x0033e8fd
};

// Operands decoded with the original Structs::<Command>::Read field order.
struct RetailScriptCommand {
    int32_t opcode = 0;
    uint32_t sourceIndex = 0;                  // Index in the CityScriptProgram record list.
    std::array<int32_t, 4> integers{};         // integers[n] is argumentN (argument == argument1).
    std::array<std::string, 4> strings{};
    const std::string& text(int argument) const { return strings.at(argument); }
    int32_t number(int argument) const { return integers.at(argument); }
};

struct RetailScriptOpcodeInfo {
    int32_t opcode;
    const char* name;        // Structs:: name in ScriptManager::loadCommand 0x0033ddd5.
    const char* operands;    // Read order: 'S' ReadAndAllocateString, 'I' ReadInt.
    uint32_t branch;         // executeCommand jump-table target (0x00339cda is the default return true).
};
// The 97 opcodes ScriptManager::loadCommand constructs (retail data uses 93). Any other opcode yields a
// null command that ScriptManager::loadScript 0x0033ef8d does not add.
const std::vector<RetailScriptOpcodeInfo>& retailScriptOpcodes();
const RetailScriptOpcodeInfo* findRetailScriptOpcode(int32_t opcode);

struct RetailScriptDecodeReport {
    size_t scripts = 0, records = 0, commands = 0, dropped = 0, trailingBytes = 0;
    std::map<int32_t, size_t> opcodeCounts;
};
// Decodes the record payloads from loadCityScriptProgram with the loadCommand schema.
std::vector<std::vector<RetailScriptCommand>> decodeRetailScriptProgram(const CityScriptProgram& program,
                                                                        RetailScriptDecodeReport* report = nullptr);

class RetailScriptVm {
public:
    enum class State : int32_t { locked = 0, frozen = 1, running = 2, waitingForChild = 3 };
    static constexpr int32_t anyContext = -1;

    // ScriptManager::loadScript 0x0033ef8d: scripts in file order; scripts starting
    // with opcode 4 enter State2 once a host is bound (activateStartupScripts).
    explicit RetailScriptVm(std::vector<std::vector<RetailScriptCommand>> scripts);
    // OG-702: the host of the world whose objects the scripts hold. A Script keeps object handles from one call to the
    // next (Script +0x44, the source of a waiting checkpoint; Target +4), and a handle is valid only for the host that
    // returned it. A VM with an owner therefore runs on it alone: no caller has to bind it, and bind throws for any
    // other host. It is set once, before the first script starts, and outlives every use of the VM.
    void setOwner(RetailScriptHost& host);
    RetailScriptHost* owner() const { return worldOwner; }
    // The host of one call, for a VM without an owner (NULL ends the binding).
    void bind(RetailScriptHost* host);
    // OG-280b: the host bound now (NULL when none), so a nested binding can restore it.
    RetailScriptHost* boundHost() const { return world; }

    // loadScript tail: setState(State2, AnyContext) for opcode-4 scripts. Returns unknown92.
    int32_t activateStartupScripts();
    // ScriptManager::resetGame 0x0033ed95 script loop. Returns the new unknown92 count.
    int32_t resetScripts(bool skipAutomaticScripts, int32_t scriptId);
    // The script loop in ScriptManager::update 0x0033f511 (the remainder of update is OG-115).
    void executeRunningScripts(int32_t elapsed);
    void execute(uint32_t id, int32_t elapsed);                       // Script::execute 0x0033cf55
    bool nextCommand(uint32_t id, int32_t index);                     // Script::nextCommand 0x0033ce19
    void rewind(uint32_t id);                                         // Script::rewind 0x003399f1
    void setState(uint32_t id, State state, int32_t context);         // Script::setState 0x0033922d
    void freezeRunningScripts(std::optional<uint32_t> except, int32_t context); // 0x0033e9c1
    void unlockFrozenScripts();                                       // 0x0033ecc1
    void rewindRunningScripts();                                      // 0x0033ec05
    void reachRunningCommand(int32_t command);                        // 0x0033d271
    void skipBlockingCommands() { ++m.commandCursor; }                // 0x0033d035
    void resumeBlockingCommands();                                    // 0x0033d3d1
    bool areBlockingCommandsSkipped() const { return static_cast<int32_t>(m.commandCursor) > 0; } // 0x0033d03d
    bool isInCinematic();                                             // 0x0033d04d

    // Script fields (Script.h layout) for inspection by bindings and tests.
    size_t scriptCount() const { return scripts.size(); }
    State state(uint32_t id) const { return script(id).state; }
    int32_t context(uint32_t id) const { return script(id).context; }
    int32_t commandIndex(uint32_t id) const { return script(id).commandIndex; }
    int32_t commandCount(uint32_t id) const { return static_cast<int32_t>(script(id).commands.size()); }
    int32_t counter(uint32_t id) const { return script(id).unknown40; }
    RetailScriptObject source(uint32_t id) const { return script(id).source; }
    std::optional<uint32_t> parent(uint32_t id) const { return script(id).parent; }
    int32_t missionId(uint32_t id) const { return script(id).missionId; }
    const RetailScriptCommand* peekCommand(uint32_t id, int32_t offset) const;
    // ScriptManager::findObject 0x0033ed19 ("Player", "Me", else GameObjectManager::GetGameObjectByName(name, false))
    // over the bound host. OG-481: public for Widgets::Mission::OnEvent 0x2ed215's start (ScriptManager's own method).
    RetailScriptObject findObject(const std::string& name);
    const std::map<RetailScriptObject, int32_t>& objectActions(uint32_t id) const { return script(id).actions; }

    // ScriptManager statics/fields owned by Script.cpp's command code.
    struct ManagerState {
        uint32_t commandCursor = 0;  // +20
        int32_t taggedCount = 0;     // +96
        int32_t unknown84 = 1, unknown88 = 0; // cinematic bar animations chosen by Dialog (ctor 0x0033cfb9)
        int32_t unknown100 = -1;     // saved objective text
        int32_t fadeTime = -999, fadeIntensity = -999; // s_fadeTime / s_fadeIntensity
        int32_t raceTimer = 0, raceTimeSeconds = 0;     // s_raceTimer / s_raceTimeSeconds
        RetailScriptObject me = 0;   // s_me
    };
    const ManagerState& manager() const { return m; }
    // OG-354: ScriptManager::draw 0x33fe71's clamp stores into s_fadeIntensity (0x33ff96 / 0x33ffa6).
    void setFadeIntensity(int32_t value) { m.fadeIntensity = value; }
    // OG-757: +0x54 / +0x58 of the application's ScriptManager, which a new game's loadScript does not write.
    void setBarAnimations(const std::array<int32_t, 2>& value) { m.unknown84 = value[0]; m.unknown88 = value[1]; }
    void taggedKilled() { if (m.taggedCount > 0) --m.taggedCount; } // ScriptManager::taggedKilled 0x0033cfed
    float driveBadPoints() const { return driveBad.points; }

private:
    struct Script {
        std::vector<RetailScriptCommand> commands;
        std::map<RetailScriptObject, int32_t> actions; // objectActions (std::map<LevelObject*, int>)
        int32_t commandIndex = 0;
        int32_t unknown40 = -1;
        bool unknown44 = false;
        State state = State::locked;
        int32_t context = -1;
        std::optional<uint32_t> parent;
        int32_t missionId = -1;
        RetailScriptObject source = 0;
        RetailScriptObject unknown72 = 0;
        bool ended() const { return commandIndex == static_cast<int32_t>(commands.size()); }
    };
    struct DriveBad {
        float points = 0, lastHealth = 0, speed = 0, jumping = 0, drifting = 0, wanted = 0;
        int32_t lastWanted = 0;
        RetailScriptObject vehicle = 0;
    };

    RetailScriptHost& host();
    Script& script(uint32_t id);
    const Script& script(uint32_t id) const;
    Script& findScript(int32_t id);
    RetailScriptObject require(RetailScriptObject object, const RetailScriptCommand& command) const;
    void finalize(uint32_t id);                                    // Script::finalize 0x00339c81
    void lockScript(int32_t id);                                   // Script::lockScript 0x0033993d
    void unlockScript(int32_t id);                                 // Script::unlockScript 0x00339269
    void executeSubScript(uint32_t id, int32_t child, int32_t command); // 0x0033cf15
    bool executeCommand(uint32_t id, const RetailScriptCommand& command, int32_t elapsed, int32_t argument);
    bool waitCheckpoint(uint32_t id, const RetailScriptCommand& command);
    bool waitEscape(uint32_t id, const RetailScriptCommand& command);
    bool driveBadly(uint32_t id, int32_t elapsed);
    void releaseCheckpoint(Script& target);
    void cameraToPlayer(float seconds);
    void addAi(RetailScriptObject object, bool shop);
    static void setAction(Script& s, RetailScriptObject object, int32_t action);   // 0x0033999d
    static void unsetAction(Script& s, RetailScriptObject object, int32_t action); // 0x003398b5

    std::vector<Script> scripts;
    RetailScriptHost* world = nullptr;
    RetailScriptHost* worldOwner = nullptr; // OG-702
    ManagerState m;
    DriveBad driveBad;
};

// OG-430: one script's step of ScriptManager::rewindRunningScripts 0x33ec05 (0x33ec4c..0x33ecaa), taken only for a
// script whose +0x38 context equals PlayerTest +0x1ac (0x33ec46..0x33ec4a). getState 2 (running): Script::rewind
// 0x3399f1, then setState(0, -1) when getParent is set (0x33ec88..0x33eca4); getState 1 (frozen) or 3 (waiting for a
// child): Script::rewind, then setState(2, -1) (0x33ec70..0x33ec80); getState 0: nothing. RetailScriptVm and
// RetailScriptStateTable share it.
struct RetailRewindStep {
    bool rewind = false;
    std::optional<RetailScriptVm::State> state; // the setState that follows Script::rewind, if any
};
RetailRewindStep retailRewindRunningScriptStep(RetailScriptVm::State state, bool hasParent);

// OG-430: the Script +0x30 states (and +0x38 contexts) of a world that runs no ScriptManager over its scripts:
// CityRender's opening route, whose commands are the route's own steps (city_assets' CityPostFightScene). It keeps
// the states the route's UnlockScript (3, Script::unlockScript 0x339269 = setState(2, -1)), Script::finalize
// 0x339c81 (setState(0, -1) once the last command ran) and SaveGame::LoadAndApply (resetGame, then setState(2) of
// each saved script) give, so ScriptManager::rewindRunningScripts 0x33ec05 can choose the scripts it rewinds.
// Only top-level scripts are tracked (no getParent): a route script's PlayScript (105) child is not, and its parent,
// waiting for it in state 3, ends rewound in state 2 exactly as a running script without parent does.
class RetailScriptStateTable {
public:
    using State = RetailScriptVm::State;
    struct Rewound {
        int32_t id;
        State state; // the state after the rewind's setState (or the kept state)
        bool operator==(const Rewound& other) const { return id == other.id && state == other.state; }
    };
    State state(int32_t id) const;
    // Script::setState 0x33922d: a running state takes the given context, -1 the player's; a running state in
    // another context is frozen (1) instead.
    void setState(int32_t id, State state, int32_t context, int32_t playerContext);
    void unlock(int32_t id, int32_t playerContext) { setState(id, State::running, RetailScriptVm::anyContext, playerContext); }
    void finalize(int32_t id); // Script::finalize 0x339c81 of a top-level script: rewind, setState(0, -1)
    void clear() { scripts.clear(); } // ScriptManager::resetGame 0x33ed95 locks every script
    // ScriptManager::rewindRunningScripts 0x33ec05's script loop, in ScriptManager +0 order (the script id): the
    // scripts of `playerContext` whose Script::rewind ran, with their state after the loop. The caller runs each
    // rewound script's command 0 (and Mission::idle 0x3365a5, 0x33ec66).
    std::vector<Rewound> rewindRunningScripts(int32_t playerContext);
    std::vector<int32_t> running() const;

private:
    struct Entry {
        State state = State::locked;
        int32_t context = -1;
    };
    std::map<int32_t, Entry> scripts;
};

// ---------------------------------------------------------------------------------------------
// OG-171: ScriptManager::resetGame(bool, int) 0x0033ed95 and ScriptManager::loadGame(bool)
// 0x0033ef25 (SCRIPT_VM.md "resetGame and loadGame").

// The Script loop of resetGame (0x0033ee7a..0x0033eef2) over any script table. `Scripts` provides
// int32_t count() (ScriptManager +8, re-read every iteration), bool find(int32_t) (findScript
// 0x0033d021 != NULL), rewind(int32_t) (Script::rewind 0x003399f1), setState(int32_t,
// RetailScriptVm::State, int32_t context) (Script::setState 0x0033922d) and
// const RetailScriptCommand* peekCommand(int32_t) (Script::peekCommand(0) 0x003390e5).
// Returns the value the loop leaves in ScriptManager +0x5c (zeroed first, then one increment per
// automatic script started).
template <class Scripts> int32_t retailResetGameScriptLoop(Scripts& scripts, bool skipAutomaticScripts,
                                                           int32_t scriptId)
{
    int32_t unknown92 = 0;
    for (int32_t id = 0; id < scripts.count(); ++id) {
        if (!scripts.find(id)) continue;
        scripts.rewind(id);
        scripts.setState(id, RetailScriptVm::State::locked, RetailScriptVm::anyContext);
        if (id == scriptId) {
            scripts.setState(id, RetailScriptVm::State::running, RetailScriptVm::anyContext);
            continue;
        }
        if (skipAutomaticScripts) continue;
        const RetailScriptCommand* first = scripts.peekCommand(id);
        // `ldr r3, [r0]` on the peekCommand(0) result: the original dereferences NULL.
        if (!first) throw RetailScriptError("Empty script " + std::to_string(id) + " (peekCommand(0) is null).");
        if (first->opcode != 4 || scriptId != -1) continue;
        scripts.setState(id, RetailScriptVm::State::running, RetailScriptVm::anyContext);
        ++unknown92;
    }
    return unknown92;
}

// The ScriptManager / WantedLevelManager singletons resetGame and loadGame reach (the
// application's own ScriptManager): Script.cpp, Mission.cpp and WantedLevelManager.cpp.
class RetailScriptGameManager {
public:
    virtual ~RetailScriptGameManager() = default;
    virtual void missionIdle() = 0;              // ScriptManager::missionIdle 0x0033d2e1 (Mission::idle if +0x3c)
    virtual void setWantedLevel(int32_t level) = 0; // WantedLevelManager::getInstance() 0x002dba05, +8 store
    virtual void processWantedLevel() = 0;       // WantedLevelManager::_processWantedLevel 0x00342e05
    // The Script loop (retailResetGameScriptLoop over the manager's scripts). Returns +0x5c.
    virtual int32_t resetScripts(bool skipAutomaticScripts, int32_t scriptId) = 0;
    virtual bool findScript(int32_t id) = 0;     // ScriptManager::findScript 0x0033d021 != NULL
    virtual void completeScript(int32_t id, int32_t context) = 0; // Script::setState(2, context) 0x0033922d
};

// Every other callee of resetGame and loadGame, in call order. Required; no defaults.
class RetailScriptGameWorld {
public:
    virtual ~RetailScriptGameWorld() = default;
    // ---- resetGame
    // GameObjectManager::GetFirst(s_gom, 0) 0x00314ff5, then LevelObject +0xc (next), read after
    // the object's calls. Zero ends the list.
    virtual RetailScriptObject firstGameObject() = 0;
    virtual RetailScriptObject nextGameObject(RetailScriptObject object) = 0;
    virtual int32_t objectCategory(RetailScriptObject object) = 0; // LevelObject::s_type[+0x24 byte]
    virtual void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) = 0; // 0x0033e975
    virtual void setSceneNodeVisible(RetailScriptObject object, bool visible) = 0; // LevelObject +0x10, vt+0x50
    virtual void shopLock(RetailScriptObject shop) = 0;               // Shop::lock 0x00306341
    virtual int32_t playerMaxHealth() = 0;                            // (PlayerTest +4) vt+0x4c (getMaxHealth)
    virtual void setPlayerHealth(int32_t health) = 0;                 // PlayerTest +0xe0 store
    virtual void setPlayerCash(int32_t cash) = 0;                     // PlayerTest::setCash 0x00300ded
    virtual void playerSwitchWeapon(bool unarmed) = 0;                // PlayerTest::switchWeapon(bool) 0x003016b5
    virtual void setPlayerActiveContextArmor(int32_t value) = 0;      // PlayerTest +0x1fc[+0x1ac] raw store
    virtual void setFlag(RetailSaveFlag flag, bool value) = 0;        // the seven tutorial / cutscene statics
    virtual void lockAllWeapons() = 0;                                // Application +0x50, WeaponManager 0x003319a1
    virtual void resetNumMissionStat() = 0;                           // AchievementManager::resetNumMissionStat 0x00344ff1
    // ---- loadGame
    // (PlayerTest::GetPlayer() +4) vt+0x8c: setAnimation(const char*, int, bool, bool, bool).
    virtual void playerSetAnimation(const char* name, int32_t speed, bool a, bool b, bool c) = 0;
    // SaveGame::LoadAndApply(SaveGame::GetDefaultFilename()) 0x0034425d over `target`
    // (production: loadAndApplyRetailGame over the save directory).
    virtual bool loadAndApplySave(RetailSaveTarget& target) = 0;
    // LoadAndApply's callees outside ScriptManager (all of RetailSaveTarget except resetGame,
    // findScript and completeScript, which are never called on it).
    virtual RetailSaveTarget& saveWorld() = 0;
};

// ScriptManager::resetGame(skipAutomaticScripts, scriptId) 0x0033ed95; `unknown92` is +0x5c.
void retailScriptManagerResetGame(RetailScriptGameManager& manager, RetailScriptGameWorld& world,
                                  int32_t& unknown92, bool skipAutomaticScripts, int32_t scriptId);
// ScriptManager::loadGame(reset) 0x0033ef25. LoadAndApply's resetGame(true, -1) runs
// retailScriptManagerResetGame on the same manager.
void retailScriptManagerLoadGame(RetailScriptGameManager& manager, RetailScriptGameWorld& world,
                                 int32_t& unknown92, bool reset);
