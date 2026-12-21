#pragma once

// OG-120 original side missions (SIDE_MISSIONS.md): SideMission (SideMission.cpp, all of it),
// TaxiSideMission, AmbulanceSideMission, DeliverySideMission, SideMissionManager, the
// GSSideMissionMenu confirm state (ctor 0x2e3415, update 0x2e365d, dtor 0x2e33f1) and
// MissionConditionDriveWell (ctor 0x337151, evaluate 0x336e11, dtor 0x337359). Every function is
// `matched` in functions.tsv; the port follows the matched C++ statement by statement and was
// compared with the original ARM execution (tests/retail_side_mission.cpp). Every callee outside
// these files is a host method that names its original callee; there are no defaults.

#include "retail_physic_material_types.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using RetailSideMissionVector = std::array<float, 3>;
// An opaque LevelObject handle of the binding (a Checkpoint, NPC or Vehicle); 0 is null.
using RetailSideMissionObject = uint64_t;

class RetailSideMissionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The callees of SideMission.cpp, the three kind files, SideMissionManager.cpp and
// GSSideMissionMenu.cpp, in source order of first use.
class RetailSideMissionHost {
public:
    virtual ~RetailSideMissionHost() = default;

    // ---- ScriptManager ----
    virtual void freezeRunningScripts() = 0;  // ScriptManager::freezeRunningScripts(0, PlayerTest::AnyContext) 0x33e9c1
    virtual void unlockFrozenScripts() = 0;   // ScriptManager::unlockFrozenScripts 0x33ecc1
    // ScriptManager::displayOnMinimap(LevelObject*, bool, bool) 0x33e975.
    virtual void displayOnMinimap(RetailSideMissionObject object, bool visible, bool animate) = 0;
    virtual int32_t missionState() = 0;       // ScriptManager::getMission 0x33d08d -> Mission::getState 0x335c99
    virtual void pauseScripts() = 0;          // ScriptManager::pause 0x33d105
    virtual void resumeScripts() = 0;         // ScriptManager::resume 0x33cffd

    // ---- HUD and menus ----
    // CHudManager +172 message172 / +176 message176: Message::setMessage(int, int, eText) 0x329189.
    virtual void message172(int32_t text, int32_t duration, int32_t slot) = 0;
    virtual void message176(int32_t text, int32_t duration, int32_t slot) = 0;
    virtual void message176Text(const std::string& text, int32_t duration) = 0; // Message::setMessage(const char*, int) 0x328e9d
    virtual std::string getString(int32_t id) = 0;      // Application +0x44 StringManager::getString 0x34bb5d
    // MenuManager::setText(eText, const char*, 0) 0x2e51fd; nullopt is the null text.
    virtual void setMenuText(int32_t slot, const std::optional<std::string>& text) = 0;
    virtual bool menuText(int32_t slot) = 0;            // MenuManager::getText(eText) 0x2e3f49 != 0
    virtual void toggleRadio(bool on) = 0;              // CHudManager::toggleRadioCB 0x3237bd
    // SoundManager +140 = true; playEx(sound, 0, false, 1.0f, 0, true, 1.0f, 0) 0x352b69; +140 = false.
    virtual void playSound(int32_t sound) = 0;
    virtual void clearTouchScreen() = 0;                // Application +0x2c TouchScreenBase::clear 0x34c399
    virtual void hideHud() = 0;                         // CHudManager::hide 0x323d69
    virtual void showHud() = 0;                         // CHudManager::show 0x3235b1
    virtual int32_t menuDepth() = 0;                    // MenuManager::getDepth 0x2e465d
    virtual void hideMenuTexts() = 0;                   // MenuManager::hideTexts 0x2e4185
    virtual void showMenuTexts() = 0;                   // MenuManager::showTexts 0x2e4161
    // MenuManager::getState("Confirm") 0x2e4229 then Menus::Dialog::SetMessage 0x2e75dd.
    virtual void setConfirmMessage(int32_t text) = 0;
    virtual void pushConfirm() = 0;                     // MenuManager::push("Confirm", false) 0x2e64bd
    // MenuManager::getState("Confirm") 0x2e4229 then Menus::Confirm::Confirmed 0x2e7385.
    virtual bool confirmed() = 0;
    virtual void pushFade() = 0;                        // StateMachine::pushState<GSFade> 0x346cc1
    virtual void pushSideMissionMenu() = 0;             // StateMachine::pushState<GSSideMissionMenu> 0x347a31
    virtual void popState() = 0;                        // StateMachine::popState 0x2d63f9
    virtual int32_t lrand48() = 0;                      // lrand48

    // ---- player, vehicles and level objects ----
    virtual RetailSideMissionObject playerVehicle() = 0; // PlayerTest +0xc0 (Character::getVehicle 0x2f1459)
    virtual RetailSideMissionVector position(RetailSideMissionObject object) = 0; // LevelObject::GetPosition (vt+0x30)
    virtual int32_t metatype(RetailSideMissionObject object) = 0;                  // LevelObject::GetMetatype 0x316a51
    virtual bool immobilized(RetailSideMissionObject vehicle) = 0;                 // Vehicle +1006
    virtual void immobilize(RetailSideMissionObject vehicle) = 0;                  // Vehicle::immobilize 0x30a231
    virtual void mobilize(RetailSideMissionObject vehicle) = 0;                    // Vehicle::mobilize 0x30a3e5
    virtual void stopVehicle(RetailSideMissionObject vehicle) = 0;                 // Vehicle::Stop (vt+0x70) 0x309ead
    virtual void addCash(int32_t amount, int32_t duration) = 0;     // PlayerTest::addCash 0x301389
    virtual void recordMissionCash(int32_t amount) = 0;             // AchievementManager::recordMissionCash 0x345b65
    virtual void recordTaxiSideMission() = 0;                       // AchievementManager::recordTaxiSideMission 0x345a11
    virtual void recordDeliverySideMission() = 0;                   // AchievementManager::recordDeliverySideMission 0x3459f1
    virtual void recordAmbulanceSideMission() = 0;                  // AchievementManager::recordAmbulanceSideMission 0x345a01

    // ---- GameObjectManager and checkpoints ----
    // GameObjectManager::GetFirst(list) 0x314ff5 followed by the LevelObject +0xc next chain.
    virtual std::vector<RetailSideMissionObject> gameObjects(int32_t list) = 0;
    virtual int32_t objectType(RetailSideMissionObject object) = 0; // LevelObject::s_type[LevelObject +0x24]
    virtual RetailSideMissionObject createGameObject(int32_t metatype) = 0; // CreateGameObjectFromMetatype 0x315969
    // PhysicAttributes::GetRandomDestination(material, surface, origin, minimum, maximum) 0x31aa5d.
    virtual RetailSideMissionVector randomDestination(uint16_t material, uint16_t& surface,
        const RetailSideMissionVector& origin, float minimum, float maximum) = 0;
    virtual void setPosition(RetailSideMissionObject object, const RetailSideMissionVector& position) = 0; // vt+0x40
    virtual void enable(RetailSideMissionObject checkpoint) = 0;    // Checkpoint::enable (vt+0x74) 0x2f7569
    virtual void disable(RetailSideMissionObject checkpoint) = 0;   // LevelObject::disable (vt+0x78) 0x316e81
    virtual int32_t checkpointRadius(RetailSideMissionObject checkpoint) = 0; // Checkpoint +84
    virtual void removeAndDestroy(RetailSideMissionObject object) = 0; // GameObjectManager::RemoveAndDestroy (vt+0xc) 0x315f05
    virtual void removeObject(RetailSideMissionObject object) = 0;     // GameObjectManager::Remove (vt+8) 0x314f15
    virtual void addObject(RetailSideMissionObject object, int32_t list) = 0; // GameObjectManager::Add 0x31502d
    // GameObjectManager::spawnNPC(metatype, behavior, position, region, surface) 0x316385.
    virtual RetailSideMissionObject spawnNpc(int32_t metatype, int32_t behavior, const RetailSideMissionVector& position,
                                             uint16_t region, uint16_t surface) = 0;
    virtual uint32_t objectFlags(RetailSideMissionObject object) = 0;             // LevelObject +4
    virtual void setObjectFlags(RetailSideMissionObject object, uint32_t flags) = 0;

    // ---- the passenger NPC ----
    // Character::setAnimation(int, float, bool, bool, bool) (vt+0xa0) 0x2f1d91.
    virtual void setAnimation(RetailSideMissionObject npc, int32_t animation, float speed, bool loop, bool a, bool b) = 0;
    virtual bool isCurrentAnimation(RetailSideMissionObject npc, int32_t animation) = 0; // 0x2f156d
    virtual void die(RetailSideMissionObject npc, bool flag) = 0;              // NPC::die (vt+0xa8) 0x2ff01d
    virtual void goToIdle(RetailSideMissionObject npc) = 0;                    // Character::goToIdle 0x2f1cfd
    virtual void removeAi(RetailSideMissionObject npc) = 0;                    // AIManager::removeAI(NPC*) 0x3407e5
    virtual void addAi(RetailSideMissionObject npc, int32_t state) = 0;        // AIManager::addAI(NPC*, StateID) 0x340455
    virtual void turnToward(RetailSideMissionObject npc, const RetailSideMissionVector& point) = 0; // 0x2f3e99
    virtual void show(RetailSideMissionObject npc) = 0;                        // Character::show 0x2f4659
    virtual void hide(RetailSideMissionObject npc) = 0;                        // Character::hide 0x2f31bd
    virtual void resetCollisions(RetailSideMissionObject npc) = 0;             // Character::resetCollisions 0x2f3091
    virtual void removeCollisions(RetailSideMissionObject npc) = 0;            // Character::removeCollisions 0x2f2b69
    // NPC::goToVehicle(Vehicle*, bool, bool, bool, bool) (vt+0xe0) 0x2fe169.
    virtual void goToVehicle(RetailSideMissionObject npc, RetailSideMissionObject vehicle, bool a, bool b, bool c, bool d) = 0;
    virtual void getOutOfVehicle(RetailSideMissionObject npc, bool a, bool b) = 0; // Character::getOutOfVehicle 0x2f4ead
};

// SideMission (SideMission.h). The kind-specific virtuals (vt+0 .. vt+0x28) are the subclasses'.
class RetailSideMission {
public:
    enum class Kind { taxi, ambulance, delivery };
    virtual ~RetailSideMission() = default;
    virtual Kind kind() const = 0;

    void init();                                              // 0x346b5d
    bool inProgress() const { return activeState != 0; }      // 0x346b7d
    bool finished() const { return stopReason == 1 || stopReason == 2; } // 0x346b8d
    void start(RetailSideMissionHost& host);                  // 0x346d1d
    int32_t getTimer() const { return timer; }                // 0x346b89
    int32_t getReward() const { return static_cast<int32_t>(reward); } // 0x346ba1
    void updateTimer(RetailSideMissionHost& host, int32_t elapsed); // 0x3470d1
    void update(RetailSideMissionHost& host, int32_t elapsed);      // 0x347245
    void stop(RetailSideMissionHost& host, bool showMessage);       // 0x346fd1

    virtual int32_t getMoneyReward() const = 0;
    virtual int32_t getGoalMessage() const = 0;
    virtual int32_t getStartMessage() const = 0;
    virtual int32_t getEndMessage() const = 0;
    virtual int32_t getObj1Message() const = 0;
    virtual int32_t getObj2Message() const = 0;

    // Static helpers (SideMission.cpp).
    static void getRange(float& minimum, float& maximum, int32_t level, int32_t baseMin, int32_t baseMax,
                         int32_t finalMin, int32_t finalMax);                                     // 0x346b09
    static float calculateMoney(const RetailSideMissionVector& start, const RetailSideMissionVector& destination,
                                int32_t baseRate, int32_t multiplier);                           // 0x347619
    static int32_t calculateTime(const RetailSideMissionVector& from, const RetailSideMissionVector& to,
                                 int32_t timePerKilometer, int32_t level);                       // 0x3476c1

    struct Fields {
        int32_t activeState;            // +4
        int32_t difficulty;             // +8
        int32_t timer;                  // +0xc
        float reward;                   // +0x10
        int32_t stopReason;             // +0x14
        RetailSideMissionObject passenger; // +0x18
    };
    Fields fields() const { return {activeState, difficulty, timer, reward, stopReason, passenger}; }

protected:
    virtual void begin(RetailSideMissionHost& host, RetailSideMissionVector position, int32_t level, int32_t& time,
                       float& money) = 0;                                                        // vt+0
    virtual bool pickUp(RetailSideMissionHost& host, RetailSideMissionVector position, int32_t& time, float& money,
                        int32_t elapsed) = 0;                                                    // vt+4
    virtual bool dropOff(RetailSideMissionHost& host, RetailSideMissionVector position) = 0;     // vt+8
    virtual void end() {}                                                                        // vt+0xc (empty in all kinds)
    virtual void clean(RetailSideMissionHost& host) = 0;                                         // vt+0x10

    void fadeInFadeOut(RetailSideMissionHost& host) { host.pushFade(); }                         // 0x346ce1
    void removeNPC(RetailSideMissionHost& host);                                                 // 0x346e31
    void addNPC(RetailSideMissionHost& host, int32_t metatype, int32_t behavior, const RetailSideMissionVector& position,
                uint16_t region, uint16_t surface);                                              // 0x346f05
    static void getCheckpoints(RetailSideMissionHost& host, int32_t metatype,
                               std::vector<RetailSideMissionObject>& checkpoints);               // 0x346e55
    static RetailSideMissionObject enableCheckpoints(RetailSideMissionHost& host,
        std::vector<RetailSideMissionObject>& checkpoints, const RetailSideMissionVector& position); // 0x3470f9
    static void disableCheckpoints(RetailSideMissionHost& host, std::vector<RetailSideMissionObject>& checkpoints); // 0x346f9d
    static RetailSideMissionObject addCheckpoint(RetailSideMissionHost& host, int32_t metatype,
        const RetailSideMissionVector& origin, float minimum, float maximum, uint16_t material, uint16_t& surface); // 0x346dd1
    static void removeCheckpoint(RetailSideMissionHost& host, RetailSideMissionObject& checkpoint); // 0x346ec5
    static bool isInCheckpointsRange(RetailSideMissionHost& host, const RetailSideMissionVector& position,
                                     std::vector<RetailSideMissionObject>& checkpoints);         // 0x346f55
    static bool isInCheckpointRange(RetailSideMissionHost& host, const RetailSideMissionVector& position,
                                    RetailSideMissionObject checkpoint);                         // 0x346d3d

    // PhysicAttributes::MATERIAL_TYPE_SIDEWALK (GOT 0x970), read at each call: the world session's
    // runtime table, which LoadArrays fills. Unbound: the .data image (1).
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
    uint16_t sidewalk() const { return static_cast<uint16_t>(materialTypes->sidewalk()); }

    int32_t difficulty = 1;
    RetailSideMissionObject passenger = 0;

private:
    friend class RetailSideMissionManager;
    int32_t activeState = 0;
    int32_t timer = -9999;
    float reward = 0.0f;
    int32_t stopReason = 0;
};

// TaxiSideMission (vehicles/TaxiSideMission.cpp): begin 0x34810d, pickUp 0x347f85, dropOff 0x347f11,
// clean 0x347ebd, messages 0x347e65..0x347e85, money reward 0x347e5d.
class RetailTaxiSideMission final : public RetailSideMission {
public:
    RetailTaxiSideMission() { init(); }                                  // 0x347ee9
    Kind kind() const override { return Kind::taxi; }
    int32_t getMoneyReward() const override { return 3000; }
    int32_t getGoalMessage() const override { return 0x30e9; }
    int32_t getStartMessage() const override { return 0x30e8; }
    int32_t getEndMessage() const override { return 0x30f5; }
    int32_t getObj1Message() const override { return 0x30ea; }
    int32_t getObj2Message() const override { return 0x30eb; }
    RetailSideMissionObject currentCheckpoint() const { return checkpoint; }
    int32_t boardingDelay() const { return pickupDelay; }

protected:
    void begin(RetailSideMissionHost&, RetailSideMissionVector, int32_t, int32_t&, float&) override;
    bool pickUp(RetailSideMissionHost&, RetailSideMissionVector, int32_t&, float&, int32_t) override;
    bool dropOff(RetailSideMissionHost&, RetailSideMissionVector) override;
    void clean(RetailSideMissionHost&) override;

private:
    RetailSideMissionObject checkpoint = 0; // +0x1c
    int32_t pickupDelay = 0;                // +0x20
};

// AmbulanceSideMission: ctor 0x3461f9, begin 0x345fd5, pickUp 0x346395, dropOff 0x345fa9, clean 0x345f95.
class RetailAmbulanceSideMission final : public RetailSideMission {
public:
    explicit RetailAmbulanceSideMission(RetailSideMissionHost& host);
    Kind kind() const override { return Kind::ambulance; }
    int32_t getMoneyReward() const override { return 2000; }
    int32_t getGoalMessage() const override { return 0x30ed; }
    int32_t getStartMessage() const override { return 0x30ec; }
    int32_t getEndMessage() const override { return 0x30f6; }
    int32_t getObj1Message() const override { return 0x30ee; }
    int32_t getObj2Message() const override { return 0x30ef; }
    RetailSideMissionObject currentCheckpoint() const { return checkpoint; }
    const std::vector<RetailSideMissionObject>& hospitals() const { return dropOffCheckpoints; }

protected:
    void begin(RetailSideMissionHost&, RetailSideMissionVector, int32_t, int32_t&, float&) override;
    bool pickUp(RetailSideMissionHost&, RetailSideMissionVector, int32_t&, float&, int32_t) override;
    bool dropOff(RetailSideMissionHost&, RetailSideMissionVector) override;
    void clean(RetailSideMissionHost&) override;

private:
    RetailSideMissionObject checkpoint = 0;                 // +0x1c
    std::vector<RetailSideMissionObject> dropOffCheckpoints; // +0x20 (metatype 24)
};

// DeliverySideMission: ctor 0x346805, begin 0x346655, pickUp 0x3468c9, dropOff 0x346629, clean 0x346615.
class RetailDeliverySideMission final : public RetailSideMission {
public:
    explicit RetailDeliverySideMission(RetailSideMissionHost& host);
    Kind kind() const override { return Kind::delivery; }
    int32_t getMoneyReward() const override { return 2000; }
    int32_t getGoalMessage() const override { return 0x30f1; }
    int32_t getStartMessage() const override { return 0x30f0; }
    int32_t getEndMessage() const override { return 0x30f4; }
    int32_t getObj1Message() const override { return 0x30f2; }
    int32_t getObj2Message() const override { return 0x30f3; }
    RetailSideMissionObject currentCheckpoint() const { return dropOffCheckpoint; }
    const std::vector<RetailSideMissionObject>& shops() const { return pickupCheckpoints; }

protected:
    void begin(RetailSideMissionHost&, RetailSideMissionVector, int32_t, int32_t&, float&) override;
    bool pickUp(RetailSideMissionHost&, RetailSideMissionVector, int32_t&, float&, int32_t) override;
    bool dropOff(RetailSideMissionHost&, RetailSideMissionVector) override;
    void clean(RetailSideMissionHost&) override;

private:
    std::vector<RetailSideMissionObject> pickupCheckpoints; // +0x1c (metatype 22)
    RetailSideMissionObject dropOffCheckpoint = 0;           // +0x30
};

// SideMissionManager (all statics in the original; one instance here). GSSideMissionMenu reads
// s_currentMission and calls stop/confirm, so the menu state below takes the manager.
class RetailSideMissionManager {
public:
    static constexpr int32_t missionTimerText = 15; // MenuManager::MissionTimerText

    void init(RetailSideMissionHost& host);                 // 0x347b01
    void clean();                                           // 0x347ab1
    void update(RetailSideMissionHost& host, uint32_t elapsed); // 0x347bad
    // OG-529: start has no caller in libsanangeles.so (no BL, GOT slot, relocation or data word). The radioButton
    // +0x80 press (EvVButton type 11) is not it: CDrivingControlHandler::onEvent returns for button types above 9
    // (0x32db58..0x32db5a), so the offer update step 1 makes (s_step 2) is never taken (SIDE_MISSIONS.md "OG-529").
    void start(RetailSideMissionHost& host);                // 0x347b69
    void stop(RetailSideMissionHost& host, bool showMessage); // 0x3479c5
    void draw(RetailSideMissionHost& host);                 // 0x34783d
    void confirm() { step = 4; }                            // 0x3477a1
    void setNextMissionTimer(RetailSideMissionHost& host);  // 0x3477ed
    bool isInSideMission() const;                           // 0x347815
    bool isMissionAvailable(RetailSideMissionHost& host) const; // 0x347925

    // The world session's MATERIAL_TYPE_* table for the missions init creates (and any existing ones).
    void bindMaterialTypes(const RetailPhysicMaterialTypes &table);
    RetailSideMission* currentMission() const { return current; } // s_currentMission
    int32_t currentStep() const { return step; }                    // s_step
    int32_t nextMissionTimer() const { return nextTimer; }          // s_nextMissionTimer
    RetailTaxiSideMission* taxi() const { return taxiMission.get(); }
    RetailAmbulanceSideMission* ambulance() const { return ambulanceMission.get(); }
    RetailDeliverySideMission* delivery() const { return deliveryMission.get(); }

private:
    void initMission(RetailSideMissionHost& host);          // 0x347961

    std::unique_ptr<RetailAmbulanceSideMission> ambulanceMission; // s_ambulanceSideMission
    std::unique_ptr<RetailDeliverySideMission> deliveryMission;   // s_deliverySideMission
    std::unique_ptr<RetailTaxiSideMission> taxiMission;           // s_taxiSideMission
    RetailSideMission* current = nullptr;
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
    int32_t step = 0;
    int32_t nextTimer = 0;
};

// GSSideMissionMenu (ui/GSSideMissionMenu.cpp): the confirm dialog pushed by
// SideMissionManager::start. unknown16 is the menu depth at construction.
struct RetailSideMissionMenu {
    void ctor(RetailSideMissionHost& host, const RetailSideMissionManager& manager); // 0x2e3415
    void update(RetailSideMissionHost& host, RetailSideMissionManager& manager);     // 0x2e365d
    void dtor(RetailSideMissionHost& host);                                           // 0x2e33f1

    int32_t unknown16 = 0;                       // +0x10
    RetailSideMissionObject stoppedVehicle = 0;  // +0x14
};

// ---- MissionConditionDriveWell (script opcode 72) ----

class RetailDriveWellHost {
public:
    virtual ~RetailDriveWellHost() = default;
    virtual int32_t vehicleHealth() = 0;          // Vehicle::getHealth (vt+0x50) 0x307b69
    virtual uint8_t vehicleFlags511() = 0;        // Vehicle +511 (bit 2: a pedestrian was run over)
    virtual void setVehicleFlags511(uint8_t value) = 0;
    virtual float vehicleSpeed() = 0;             // Vehicle::GetSpeed (vt+0x58) 0x307ba5 (km/h)
    virtual std::array<bool, 4> wheelContacts() = 0; // Vehicle +506..+509
    virtual float skidAmount() = 0;               // Vehicle +648
    virtual int32_t wantedLevel() = 0;            // WantedLevelManager +8
    virtual void showSpyGauge(bool show) = 0;     // CHudManager::showSpyGauge 0x323841
    virtual void useDriveWellBackground() = 0;    // CHudManager::useDriveWellBGInSpyGauge 0x323831
    virtual void useSpyBackground() = 0;          // CHudManager::useSpyBGInSpyGauge 0x323811
    virtual void setSpyGauge(float percentage) = 0; // CHudManager +0x98 spyGauge Gauge::setPercentage 0x327f91
    // printf(format, value): the evaluate penalty log (`kind` indexes retailDriveWellLog).
    virtual void log(int32_t kind, double value) = 0;
};

// The seven printf formats of evaluate, in source order.
extern const char* const retailDriveWellLog[7];

class RetailMissionConditionDriveWell {
public:
    RetailMissionConditionDriveWell(RetailDriveWellHost& host);  // 0x337151
    void destroy(RetailDriveWellHost& host);                     // ~MissionConditionDriveWell 0x337359
    bool evaluate(RetailDriveWellHost& host, int32_t elapsed);   // 0x336e11
    void draw() {}                                               // 0x336dc1
    // Not overridden: the vtable (0x4ace60) slot +0x10 is IMissionCondition::cause 0x336a6d, `return -1`.
    int32_t cause() const { return -1; }

    struct Fields {
        int32_t vehicleHealth;      // +8
        int32_t wantedLevel;        // +0xc
        float remainingScore;       // +0x10
        float speedPenalty;         // +0x14
        float jumpPenalty;          // +0x18
        float driftPenalty;         // +0x1c
        float wantedOvertimePenalty; // +0x20
    };
    Fields fields() const
    {
        return {health, wanted, remainingScore, speedPenalty, jumpPenalty, driftPenalty, wantedOvertimePenalty};
    }

private:
    int32_t health;
    int32_t wanted;
    float remainingScore = 1000.0f;
    float speedPenalty = 0.0f;
    float jumpPenalty = 0.0f;
    float driftPenalty = 0.0f;
    float wantedOvertimePenalty = 0.0f;
};
