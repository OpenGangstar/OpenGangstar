#include "retail_side_mission.h"

#include <cmath>
#include <cstdio>

// OG-120: SideMission.cpp, TaxiSideMission.cpp, AmbulanceSideMission.cpp, DeliverySideMission.cpp,
// SideMissionManager.cpp, GSSideMissionMenu.cpp and MissionConditionDriveWell.cpp, statement by
// statement (SIDE_MISSIONS.md). Single-precision arithmetic follows the retail soft-float call
// order; the file is compiled with /fp:strict.

namespace {

using Vector = RetailSideMissionVector;

// irr::core::vector3d::getLength / getDistanceFrom: (a - b), sqrt((f64)(x*x + y*y + z*z)), as f32.
float distance(const Vector& a, const Vector& b)
{
    const float x = a[0] - b[0];
    const float y = a[1] - b[1];
    const float z = a[2] - b[2];
    const float xx = x * x;
    const float yy = y * y;
    const float sum = xx + yy;
    const float zz = z * z;
    const float lengthSq = sum + zz;
    return static_cast<float>(std::sqrt(static_cast<double>(lengthSq)));
}

// getLengthSQ of (a - b) / getDistanceFromSQ.
float distanceSq(const Vector& a, const Vector& b)
{
    const float x = a[0] - b[0];
    const float y = a[1] - b[1];
    const float z = a[2] - b[2];
    const float xx = x * x;
    const float yy = y * y;
    const float sum = xx + yy;
    const float zz = z * z;
    return sum + zz;
}

constexpr int32_t noTimer = -9999;
constexpr int32_t passengerFlag = 0x80; // LevelObject +4 bit cleared by addNPC, set by stop/dropOff

} // namespace

// ---- SideMission ----

void RetailSideMission::init()
{
    activeState = 0;
    difficulty = 1;
    timer = noTimer;
    reward = 0.0f;
    stopReason = 0;
    passenger = 0;
}

void RetailSideMission::start(RetailSideMissionHost& host)
{
    stopReason = 0;
    activeState = 1;
    host.freezeRunningScripts();
}

void RetailSideMission::updateTimer(RetailSideMissionHost& host, int32_t elapsed)
{
    if (timer != noTimer) {
        timer -= elapsed;
        if (timer <= 0) {
            stopReason = 2;
            stop(host, true);
        }
    }
}

void RetailSideMission::stop(RetailSideMissionHost& host, bool showMessage)
{
    if (!inProgress()) return;
    if (showMessage) host.message172(0x304e, 3000, 9);
    host.unlockFrozenScripts();
    if (passenger) {
        host.setObjectFlags(passenger, host.objectFlags(passenger) | passengerFlag);
        host.removeObject(passenger);
        host.addObject(passenger, 0);
        if (host.isCurrentAnimation(passenger, 163)) {
            host.setAnimation(passenger, -1, 1.0f, false, false, false);
            host.die(passenger, false);
        } else {
            host.goToIdle(passenger);
            host.removeAi(passenger);
            host.addAi(passenger, 1);
        }
    }
    reward = 0.0f;
    timer = noTimer;
    activeState = 0;
    clean(host);
    host.setMenuText(RetailSideMissionManager::missionTimerText, std::nullopt);
}

void RetailSideMission::getRange(float& minimum, float& maximum, int32_t level, int32_t baseMin, int32_t baseMax,
                                 int32_t finalMin, int32_t finalMax)
{
    minimum = static_cast<float>((baseMin + level * ((finalMin - baseMin) / 10)) * 100);
    maximum = static_cast<float>((baseMax + level * ((finalMax - baseMax) / 10)) * 100);
}

float RetailSideMission::calculateMoney(const Vector& start, const Vector& destination, int32_t baseRate,
                                        int32_t multiplier)
{
    const float length = distance(start, destination);
    const float kilometers = length / 100000.0f;
    const float rate = static_cast<float>(baseRate) * kilometers;
    return rate * static_cast<float>(multiplier);
}

int32_t RetailSideMission::calculateTime(const Vector& from, const Vector& to, int32_t timePerKilometer, int32_t level)
{
    const float kilometers = distance(from, to) / 100000.0f;
    const float time = static_cast<float>(timePerKilometer) * kilometers;
    const float scaled = static_cast<float>(level) * -2.5f;
    const float factor = (scaled + 100.0f) * 0.01f;
    const int32_t seconds = static_cast<int32_t>(time * factor);
    return seconds >= 30 ? seconds * 1000 : 30000;
}

bool RetailSideMission::isInCheckpointRange(RetailSideMissionHost& host, const Vector& position,
                                            RetailSideMissionObject checkpoint)
{
    const float length = distance(position, host.position(checkpoint));
    return length <= static_cast<float>(host.checkpointRadius(checkpoint));
}

void RetailSideMission::removeCheckpoint(RetailSideMissionHost& host, RetailSideMissionObject& checkpoint)
{
    if (checkpoint) {
        host.displayOnMinimap(checkpoint, false, true);
        host.disable(checkpoint);
        host.removeAndDestroy(checkpoint);
    }
    checkpoint = 0;
}

void RetailSideMission::addNPC(RetailSideMissionHost& host, int32_t metatype, int32_t behavior, const Vector& position,
                               uint16_t region, uint16_t surface)
{
    passenger = host.spawnNpc(metatype, behavior, position, region, surface);
    host.setObjectFlags(passenger, host.objectFlags(passenger) & ~static_cast<uint32_t>(passengerFlag));
}

RetailSideMissionObject RetailSideMission::addCheckpoint(RetailSideMissionHost& host, int32_t metatype,
    const Vector& origin, float minimum, float maximum, uint16_t material, uint16_t& surface)
{
    const Vector destination = host.randomDestination(material, surface, origin, minimum, maximum);
    const RetailSideMissionObject checkpoint = host.createGameObject(metatype);
    host.setPosition(checkpoint, destination);
    host.enable(checkpoint);
    host.displayOnMinimap(checkpoint, true, true);
    return checkpoint;
}

void RetailSideMission::removeNPC(RetailSideMissionHost& host)
{
    host.removeAndDestroy(passenger);
    passenger = 0;
}

void RetailSideMission::getCheckpoints(RetailSideMissionHost& host, int32_t metatype,
                                       std::vector<RetailSideMissionObject>& checkpoints)
{
    for (const RetailSideMissionObject object : host.gameObjects(2)) {
        if (host.objectType(object) == 6 && host.metatype(object) == metatype) checkpoints.push_back(object);
    }
}

void RetailSideMission::disableCheckpoints(RetailSideMissionHost& host, std::vector<RetailSideMissionObject>& checkpoints)
{
    for (const RetailSideMissionObject checkpoint : checkpoints) {
        host.displayOnMinimap(checkpoint, false, true);
        host.disable(checkpoint);
    }
}

bool RetailSideMission::isInCheckpointsRange(RetailSideMissionHost& host, const Vector& position,
                                             std::vector<RetailSideMissionObject>& checkpoints)
{
    for (const RetailSideMissionObject checkpoint : checkpoints) {
        if (isInCheckpointRange(host, position, checkpoint)) return true;
    }
    return false;
}

RetailSideMissionObject RetailSideMission::enableCheckpoints(RetailSideMissionHost& host,
    std::vector<RetailSideMissionObject>& checkpoints, const Vector& position)
{
    // checkpoints.data[0] with no size check, as the original.
    if (checkpoints.empty()) throw RetailSideMissionError("SideMission::enableCheckpoints reads an empty array");
    size_t nearest = 0;
    float best = distanceSq(position, host.position(checkpoints[0]));
    host.enable(checkpoints[0]);
    host.displayOnMinimap(checkpoints[0], true, true);
    for (size_t i = 0; i < checkpoints.size(); ++i) {
        host.enable(checkpoints[i]);
        host.displayOnMinimap(checkpoints[i], true, true);
        const float length = distanceSq(position, host.position(checkpoints[i]));
        if (length < best) {
            best = length;
            nearest = i;
        }
    }
    return checkpoints[nearest];
}

void RetailSideMission::update(RetailSideMissionHost& host, int32_t elapsed)
{
    updateTimer(host, elapsed);
    const RetailSideMissionObject vehicle = host.playerVehicle();
    if (!vehicle) return;

    const Vector position = host.position(vehicle);
    switch (activeState) {
    case 1: {
        const int32_t goalId = getGoalMessage();
        const std::string goal = host.getString(goalId);
        char label[64];
        std::snprintf(label, sizeof(label), "%s %i/%i", goal.c_str(), difficulty, 10);
        host.message176Text(label, 3000);
        host.message172(getObj1Message(), 3000, 9);
        if (reward > 0.0f)
            reward = 0.0f;
        else
            timer = 0;
        begin(host, position, difficulty, timer, reward);
        activeState = 2;
        break;
    }
    case 2:
        if (pickUp(host, position, timer, reward, elapsed)) activeState = 3;
        break;
    case 3:
        host.message172(getObj2Message(), 3000, 9);
        activeState = 4;
        break;
    case 4:
        if (dropOff(host, position)) activeState = 5;
        break;
    case 5:
        activeState = 6;
        break;
    case 6:
        if (++difficulty > 10) {
            reward += static_cast<float>(getMoneyReward());
            host.message176(0x3049, 3000, 9);
            host.message172(getEndMessage(), 3000, 9);
            stopReason = 1;
            switch (kind()) {
            case Kind::taxi: host.recordTaxiSideMission(); break;
            case Kind::delivery: host.recordDeliverySideMission(); break;
            case Kind::ambulance: host.recordAmbulanceSideMission(); break;
            }
        }
        activeState = 0;
        break;
    }

    if (passenger && host.isCurrentAnimation(passenger, 181)) host.turnToward(passenger, host.position(vehicle));
}

// ---- TaxiSideMission ----

void RetailTaxiSideMission::clean(RetailSideMissionHost& host)
{
    removeCheckpoint(host, checkpoint);
    pickupDelay = 0;
}

bool RetailTaxiSideMission::dropOff(RetailSideMissionHost& host, Vector position)
{
    if (!isInCheckpointRange(host, position, checkpoint)) return false;
    host.immobilize(host.playerVehicle());
    host.show(passenger);
    host.resetCollisions(passenger);
    host.addAi(passenger, 0);
    host.getOutOfVehicle(passenger, false, false);
    host.setObjectFlags(passenger, host.objectFlags(passenger) | passengerFlag);
    removeCheckpoint(host, checkpoint);
    return true;
}

void RetailTaxiSideMission::begin(RetailSideMissionHost& host, Vector position, int32_t level, int32_t& time,
                                  float& money)
{
    difficulty = level;
    float minDistance, maxDistance;
    uint16_t surface = 0;
    getRange(minDistance, maxDistance, level, 300, 400, 600, 700);
    checkpoint = addCheckpoint(host, 27, position, minDistance, maxDistance, sidewalk(), surface);
    addNPC(host, -1, -1, host.position(checkpoint), sidewalk(), surface);
    host.setAnimation(passenger, 181, 1.0f, true, false, false);

    const int32_t pickupTime = calculateTime(position, host.position(checkpoint), difficulty == 1 ? 150 : 80, difficulty);
    const float pickupMoney = calculateMoney(position, host.position(checkpoint), 100, difficulty);
    time += pickupTime;
    money = pickupMoney;
    static_cast<void>(distance(position, host.position(checkpoint))); // the unused timer-text distance
}

bool RetailTaxiSideMission::pickUp(RetailSideMissionHost& host, Vector position, int32_t& time, float& money,
                                   int32_t elapsed)
{
    if (!isInCheckpointRange(host, position, checkpoint) && pickupDelay <= 0) return false;

    const bool vehicleImmobilized = host.immobilized(host.playerVehicle());
    if (!vehicleImmobilized) {
        host.immobilize(host.playerVehicle());
        pickupDelay = 500;
        host.goToVehicle(passenger, host.playerVehicle(), false, true, true, vehicleImmobilized);
        removeCheckpoint(host, checkpoint);

        float minimum, maximum;
        getRange(minimum, maximum, difficulty, 300, 400, 600, 700);
        uint16_t surface = 0;
        checkpoint = addCheckpoint(host, 23, position, minimum, maximum, sidewalk(), surface);
        const int32_t bonusTime = calculateTime(position, host.position(checkpoint), 80, difficulty);
        const float bonusMoney = calculateMoney(position, host.position(checkpoint), 100, difficulty);
        time += bonusTime;
        money += bonusMoney;
    } else {
        pickupDelay -= elapsed;
        if (pickupDelay <= 0) {
            fadeInFadeOut(host);
            host.mobilize(host.playerVehicle());
            host.hide(passenger);
            host.removeCollisions(passenger);
            return true;
        }
    }
    return false;
}

// ---- AmbulanceSideMission ----

RetailAmbulanceSideMission::RetailAmbulanceSideMission(RetailSideMissionHost& host)
{
    init();
    checkpoint = 0;
    getCheckpoints(host, 24, dropOffCheckpoints);
}

void RetailAmbulanceSideMission::clean(RetailSideMissionHost& host)
{
    removeCheckpoint(host, checkpoint);
    disableCheckpoints(host, dropOffCheckpoints);
}

bool RetailAmbulanceSideMission::dropOff(RetailSideMissionHost& host, Vector position)
{
    if (!isInCheckpointsRange(host, position, dropOffCheckpoints)) return false;
    disableCheckpoints(host, dropOffCheckpoints);
    return true;
}

void RetailAmbulanceSideMission::begin(RetailSideMissionHost& host, Vector position, int32_t level, int32_t& time,
                                       float& money)
{
    difficulty = level;
    float minDistance, maxDistance;
    uint16_t surface = 0;
    getRange(minDistance, maxDistance, level, 300, 400, 600, 700);
    checkpoint = addCheckpoint(host, 27, position, minDistance, maxDistance, sidewalk(), surface);
    addNPC(host, -1, -1, host.position(checkpoint), sidewalk(), surface);
    host.setAnimation(passenger, 163, 1.0f, true, false, false);

    const int32_t pickupTime = calculateTime(position, host.position(checkpoint), difficulty == 1 ? 150 : 80, difficulty);
    const float pickupMoney = calculateMoney(position, host.position(checkpoint), 75, difficulty);
    time += pickupTime;
    money = pickupMoney;
    static_cast<void>(distance(position, host.position(checkpoint)));
}

bool RetailAmbulanceSideMission::pickUp(RetailSideMissionHost& host, Vector position, int32_t& time, float& money,
                                        int32_t)
{
    if (!isInCheckpointRange(host, position, checkpoint)) return false;

    fadeInFadeOut(host);
    removeNPC(host);
    removeCheckpoint(host, checkpoint);
    const RetailSideMissionObject destination = enableCheckpoints(host, dropOffCheckpoints, position);
    const int32_t dropOffTime = calculateTime(position, host.position(destination), 80, difficulty);
    const float dropOffMoney = calculateMoney(position, host.position(destination), 75, difficulty);
    time += dropOffTime;
    money += dropOffMoney;
    static_cast<void>(distance(position, host.position(destination)));
    return true;
}

// ---- DeliverySideMission ----

RetailDeliverySideMission::RetailDeliverySideMission(RetailSideMissionHost& host)
{
    init();
    getCheckpoints(host, 22, pickupCheckpoints);
    dropOffCheckpoint = 0;
}

void RetailDeliverySideMission::clean(RetailSideMissionHost& host)
{
    disableCheckpoints(host, pickupCheckpoints);
    removeCheckpoint(host, dropOffCheckpoint);
}

void RetailDeliverySideMission::begin(RetailSideMissionHost& host, Vector position, int32_t level, int32_t& time,
                                      float& money)
{
    difficulty = level;
    const RetailSideMissionObject checkpoint = enableCheckpoints(host, pickupCheckpoints, position);
    const int32_t pickupTime = calculateTime(position, host.position(checkpoint), difficulty == 1 ? 150 : 65, difficulty);
    const float pickupMoney = calculateMoney(position, host.position(checkpoint), 50, difficulty);
    time += pickupTime;
    money = pickupMoney;
    static_cast<void>(distance(position, host.position(checkpoint)));
}

bool RetailDeliverySideMission::dropOff(RetailSideMissionHost& host, Vector position)
{
    if (!isInCheckpointRange(host, position, dropOffCheckpoint)) return false;
    removeCheckpoint(host, dropOffCheckpoint);
    return true;
}

bool RetailDeliverySideMission::pickUp(RetailSideMissionHost& host, Vector position, int32_t& time, float& money,
                                       int32_t)
{
    if (!isInCheckpointsRange(host, position, pickupCheckpoints)) return false;

    disableCheckpoints(host, pickupCheckpoints);
    float minimum, maximum;
    getRange(minimum, maximum, difficulty, 300, 400, 600, 700);
    uint16_t surface = 0;
    dropOffCheckpoint = addCheckpoint(host, 23, position, minimum, maximum, sidewalk(), surface);
    const int32_t dropOffTime = calculateTime(position, host.position(dropOffCheckpoint), 65, difficulty);
    const float dropOffMoney = calculateMoney(position, host.position(dropOffCheckpoint), 50, difficulty);
    time += dropOffTime;
    money += dropOffMoney;
    static_cast<void>(distance(position, host.position(dropOffCheckpoint)));
    return true;
}

// ---- SideMissionManager ----

void RetailSideMissionManager::setNextMissionTimer(RetailSideMissionHost& host)
{
    nextTimer = 2000 + host.lrand48() % 1000;
}

bool RetailSideMissionManager::isInSideMission() const
{
    return current && current->inProgress();
}

void RetailSideMissionManager::update(RetailSideMissionHost& host, uint32_t elapsed)
{
    switch (step) {
    case 0:
        initMission(host);
        if (current) {
            setNextMissionTimer(host);
            step = 1;
        }
        break;
    case 1:
        nextTimer -= static_cast<int32_t>(elapsed);
        if (isMissionAvailable(host)) {
            host.playSound(116);
            host.toggleRadio(true);
            current->init();
            step = 2;
        }
        break;
    case 3:
        step = 4;
        break;
    case 4:
        current->start(host);
        step = 5;
        break;
    case 5:
        current->update(host, static_cast<int32_t>(elapsed));
        if (!isInSideMission()) step = 6;
        break;
    case 6: {
        const int32_t cash = current->getReward();
        host.addCash(cash, 3000);
        host.recordMissionCash(cash);
        if (current->finished())
            step = 0;
        else {
            setNextMissionTimer(host);
            step = 3;
        }
        break;
    }
    }
}

bool RetailSideMissionManager::isMissionAvailable(RetailSideMissionHost& host) const
{
    if (isInSideMission()) return false;
    if (host.missionState() == 4) return false;
    return nextTimer <= 0;
}

void RetailSideMissionManager::initMission(RetailSideMissionHost& host)
{
    const RetailSideMissionObject vehicle = host.playerVehicle();
    if (!vehicle) return;
    switch (host.metatype(vehicle)) {
    case 153: current = taxiMission.get(); break;
    case 5: current = ambulanceMission.get(); break;
    case 39: current = deliveryMission.get(); break;
    }
}

void RetailSideMissionManager::stop(RetailSideMissionHost& host, bool showMessage)
{
    if (current) {
        current->stop(host, showMessage);
        current = nullptr;
    }
    host.setMenuText(missionTimerText, std::nullopt);
    host.toggleRadio(false);
    step = 0;
}

void RetailSideMissionManager::clean()
{
    ambulanceMission.reset();
    deliveryMission.reset();
    taxiMission.reset();
    current = nullptr;
}

void RetailSideMissionManager::init(RetailSideMissionHost& host)
{
    ambulanceMission = std::make_unique<RetailAmbulanceSideMission>(host);
    deliveryMission = std::make_unique<RetailDeliverySideMission>(host);
    taxiMission = std::make_unique<RetailTaxiSideMission>();
    bindMaterialTypes(*materialTypes);
    current = nullptr;
    step = 0;
}

void RetailSideMissionManager::start(RetailSideMissionHost& host)
{
    if (isMissionAvailable(host) && step == 2) {
        host.toggleRadio(false);
        host.pushSideMissionMenu();
    }
}

void RetailSideMissionManager::draw(RetailSideMissionHost& host)
{
    if (!current || host.missionState() == 4) return;
    int32_t time;
    if (isInSideMission() && (time = current->getTimer()) >= 0) {
        char text[16];
        std::snprintf(text, sizeof(text), "%02d:%02d:%01d", time / 60000, time / 1000 % 60, time % 1000 / 100);
        host.setMenuText(missionTimerText, std::string(text));
        return;
    }
    if (host.menuText(missionTimerText)) host.setMenuText(missionTimerText, std::nullopt);
}

// ---- GSSideMissionMenu ----

void RetailSideMissionMenu::ctor(RetailSideMissionHost& host, const RetailSideMissionManager& manager)
{
    host.clearTouchScreen();
    host.pauseScripts();
    host.hideHud();
    unknown16 = host.menuDepth();
    host.hideMenuTexts();
    if (!manager.currentMission()) throw RetailSideMissionError("GSSideMissionMenu::ctor reads a null s_currentMission");
    host.setConfirmMessage(manager.currentMission()->getStartMessage());
    host.pushConfirm();
    stoppedVehicle = host.playerVehicle();
    if (stoppedVehicle) host.stopVehicle(stoppedVehicle);
}

void RetailSideMissionMenu::update(RetailSideMissionHost& host, RetailSideMissionManager& manager)
{
    if (unknown16 >= host.menuDepth()) {
        if (!host.confirmed()) {
            host.playSound(219);
            manager.stop(host, true);
            host.popState();
        } else {
            host.playSound(214);
            host.popState();
            manager.confirm();
        }
    }
}

void RetailSideMissionMenu::dtor(RetailSideMissionHost& host)
{
    host.showMenuTexts();
    host.showHud();
    host.resumeScripts();
}

// ---- MissionConditionDriveWell ----

const char* const retailDriveWellLog[7] = {
    "Health penalty: %.02f)\n", "Run-over pedestrian penalty: %.02f)\n", "Speed penalty: %.02f\n",
    "Jump penalty: %.02f\n", "Drift penalty: %.02f\n", "Wanted level penalty (OT): %.02f\n",
    "Wanted level penalty (gain): %.02f\n"};

RetailMissionConditionDriveWell::RetailMissionConditionDriveWell(RetailDriveWellHost& host)
    : health(host.vehicleHealth()), wanted(host.wantedLevel())
{
    host.showSpyGauge(true);
    host.useDriveWellBackground();
}

void RetailMissionConditionDriveWell::destroy(RetailDriveWellHost& host)
{
    host.showSpyGauge(false);
    host.useSpyBackground();
}

bool RetailMissionConditionDriveWell::evaluate(RetailDriveWellHost& host, int32_t elapsed)
{
    const int32_t current = host.vehicleHealth();
    if (current != health) {
        if (current < health) {
            const float penalty = static_cast<float>((health - current) * 5);
            if (penalty > 0.0f) {
                host.log(0, penalty);
                remainingScore -= penalty;
            }
        }
        health = current;
    }

    const uint8_t flags = host.vehicleFlags511();
    if (flags & 2) {
        host.setVehicleFlags511(static_cast<uint8_t>(flags & ~2));
        host.log(1, 20.0);
        remainingScore -= 20.0f;
    }

    if (host.vehicleSpeed() > 75.0f) {
        const float penalty = static_cast<float>(elapsed * 25) / 1000.0f;
        if (penalty > 0.0f) {
            speedPenalty += penalty;
            remainingScore -= penalty;
        }
    } else if (speedPenalty > 0.0f) {
        host.log(2, speedPenalty);
        speedPenalty = 0.0f;
    }

    const std::array<bool, 4> contacts = host.wheelContacts();
    if (!contacts[0] && !contacts[1] && !contacts[2] && !contacts[3]) {
        const float penalty = static_cast<float>(elapsed * 50) / 1000.0f;
        if (penalty > 0.0f) {
            jumpPenalty += penalty;
            remainingScore -= penalty;
        }
    } else if (jumpPenalty > 0.0f) {
        host.log(3, jumpPenalty);
        jumpPenalty = 0.0f;
    }

    if (host.skidAmount() > 0.0f) {
        const float penalty = static_cast<float>(elapsed * 50) / 1000.0f;
        if (penalty > 0.0f) {
            driftPenalty += penalty;
            remainingScore -= penalty;
        }
    } else if (driftPenalty > 0.0f) {
        host.log(4, driftPenalty);
        driftPenalty = 0.0f;
    }

    const int32_t currentWanted = host.wantedLevel();
    if (currentWanted) {
        const float scaledElapsed = static_cast<float>(elapsed * 10);
        const float penalty = scaledElapsed / 1000.0f;
        if (penalty > 0.0f) {
            wantedOvertimePenalty += penalty;
            remainingScore += scaledElapsed / -1000.0f;
        }
    } else if (wantedOvertimePenalty > 0.0f) {
        host.log(5, wantedOvertimePenalty);
        wantedOvertimePenalty = 0.0f;
    }

    const int32_t previousWanted = wanted;
    if (currentWanted != previousWanted) {
        if (currentWanted > previousWanted) {
            const float penalty = static_cast<float>((currentWanted - previousWanted) * 100);
            if (penalty > 0.0f) {
                host.log(6, penalty);
                remainingScore -= penalty;
            }
        }
        wanted = currentWanted;
    }

    host.setSpyGauge((1000.0f - remainingScore) / 1000.0f);
    return remainingScore >= 0.0f;
}

void RetailSideMissionManager::bindMaterialTypes(const RetailPhysicMaterialTypes &table)
{
    materialTypes = &table;
    for (RetailSideMission* mission : {static_cast<RetailSideMission*>(ambulanceMission.get()),
                                       static_cast<RetailSideMission*>(deliveryMission.get()),
                                       static_cast<RetailSideMission*>(taxiMission.get())})
        if (mission) mission->materialTypes = &table;
}
