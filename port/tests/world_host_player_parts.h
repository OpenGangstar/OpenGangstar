#pragma once
// OG-190 test only: strict implementations of the K04 facade's other-cluster parts
// (world_host_player.h). Every method records its reach (cluster and name) and throws
// RetailOtherClusterReached, as tests/world_session_strict_hosts.h does for the host interfaces.

#include "world_host_player.h"
#include "world_host_targets.h"
#include "world_session_reach.h"

struct StrictPlayerFramePart : RetailPlayerFramePart {
    void processWantedLevel() override { retailWorldSessionReach("K05", "RetailPlayerFramePart::processWantedLevel"); }
    void controlsUpdate() override { retailWorldSessionReach("K05", "RetailPlayerFramePart::controlsUpdate"); }
    RetailActorHeadingPoint cameraPosition() override { retailWorldSessionReach("K05", "RetailPlayerFramePart::cameraPosition"); }
    bool updateAnimation(float) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::updateAnimation"); }
    RetailActorHeadingPoint rootBonePosition() override { retailWorldSessionReach("K05", "RetailPlayerFramePart::rootBonePosition"); }
    void raiseNpcVehicleEvent(std::int32_t, const std::optional<std::string> &) override {
        retailWorldSessionReach("K05", "RetailPlayerFramePart::raiseNpcVehicleEvent");
    }
    bool vehicleIsDead(const std::string &) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::vehicleIsDead"); }
    bool moveTo(const std::string &) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::moveTo"); }
    void onObjectKilled(RetailLevelObject *) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::onObjectKilled"); }
    bool orientTowards(const RetailActorHeadingPoint &) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::orientTowards"); }
    void vehicleStop(const std::string &) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::vehicleStop"); }
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(const std::string &) override {
        retailWorldSessionReach("K05", "RetailPlayerFramePart::vehicleObject");
    }
    std::optional<std::string> vehicleName(const RetailCharacterVehicle *) override {
        retailWorldSessionReach("K05", "RetailPlayerFramePart::vehicleName");
    }
    void ready(float) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::ready"); }
    void exitSniping(bool) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::exitSniping"); }
    void vehicleApplyDamage(const std::string &, std::int32_t, RetailLevelObject *, bool) override {
        retailWorldSessionReach("K05", "RetailPlayerFramePart::vehicleApplyDamage");
    }
    void retypeUsedVehicle(const std::string &) override { retailWorldSessionReach("K05", "RetailPlayerFramePart::retypeUsedVehicle"); }
    void releaseRentedVehicle(const std::string &) override {
        retailWorldSessionReach("K05", "RetailPlayerFramePart::releaseRentedVehicle");
    }
    void sampleAndSave() override { retailWorldSessionReach("K05", "RetailPlayerFramePart::sampleAndSave"); }
    bool switchCombatAnimation() override { retailWorldSessionReach("K05", "RetailPlayerFramePart::switchCombatAnimation"); }
};

struct StrictPlayerVehiclePart : RetailPlayerVehiclePart {
    void setDoorVehicle(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::setDoorVehicle"); }
    void clearDoorVehicle() override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::clearDoorVehicle"); }
    void moveToDoor(const std::string &, RetailPlayerDoor) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::moveToDoor"); }
    void syncBodyToPosition() override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::syncBodyToPosition"); }
    void faceAwayFromVehicleRight(const std::string &) override {
        retailWorldSessionReach("K06", "RetailPlayerVehiclePart::faceAwayFromVehicleRight");
    }
    void rotateSceneToVehicle(const std::string &) override {
        retailWorldSessionReach("K06", "RetailPlayerVehiclePart::rotateSceneToVehicle");
    }
    void copyVehiclePhysicInfo(const std::string &) override {
        retailWorldSessionReach("K06", "RetailPlayerVehiclePart::copyVehiclePhysicInfo");
    }
    std::int32_t metatype(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::metatype"); }
    void immobilize(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::immobilize"); }
    void mobilize(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::mobilize"); }
    void openDoor(const std::string &, bool) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::openDoor"); }
    void openDoorFromInside(const std::string &, bool) override {
        retailWorldSessionReach("K06", "RetailPlayerVehiclePart::openDoorFromInside");
    }
    void closeDoor(const std::string &, bool) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::closeDoor"); }
    RetailPlayerDoor nearestDoor(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::nearestDoor"); }
    void setDriverToPlayer(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::setDriverToPlayer"); }
    void vehicleStartDriving(const std::string &) override {
        retailWorldSessionReach("K06", "RetailPlayerVehiclePart::vehicleStartDriving");
    }
    void vehicleStopDriving(const std::string &) override {
        retailWorldSessionReach("K06", "RetailPlayerVehiclePart::vehicleStopDriving");
    }
    float vehicleSpeed(const std::string &) override { retailWorldSessionReach("K06", "RetailPlayerVehiclePart::vehicleSpeed"); }
};

struct StrictPlayerScriptPart : RetailPlayerScriptPart {
    RetailPlayerVehicleFields vehicleFields(const std::string &) override {
        retailWorldSessionReach("K07", "RetailPlayerScriptPart::vehicleFields");
    }
    bool isInCinematic() override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::isInCinematic"); }
    bool areBlockingCommandsSkipped() override {
        retailWorldSessionReach("K07", "RetailPlayerScriptPart::areBlockingCommandsSkipped");
    }
    void playerDrives(const std::optional<std::string> &) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::playerDrives"); }
    void lockControls() override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::lockControls"); }
    void unlockControls() override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::unlockControls"); }
    void enterCar(bool) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::enterCar"); }
    void exitCar(bool) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::exitCar"); }
    void cameraFollowPlayer() override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::cameraFollowPlayer"); }
    void cameraGoBehind(const std::string &) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::cameraGoBehind"); }
    void cameraGoToSide(bool) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::cameraGoToSide"); }
    void setTouchScreenInputs(bool) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::setTouchScreenInputs"); }
    void raisePlayerEvent(std::int32_t) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::raisePlayerEvent"); }
    void setAnimation(const std::optional<std::string> &, std::int32_t, float, bool, bool, bool) override {
        retailWorldSessionReach("K07", "RetailPlayerScriptPart::setAnimation");
    }
    void positionInVehicle(bool) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::positionInVehicle"); }
    void justStoleCar(const std::optional<std::string> &) override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::justStoleCar"); }
    std::uint32_t lrand48() override { retailWorldSessionReach("K07", "RetailPlayerScriptPart::lrand48"); }
    void initPhysicAttributes(std::uint16_t, std::uint16_t, const std::array<float, 3> &) override {
        retailWorldSessionReach("K07", "RetailPlayerScriptPart::initPhysicAttributes");
    }
};

struct StrictPlayerHudPart : RetailPlayerHudPart {
    bool isNearShop() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::isNearShop"); }
    void nearShop() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::nearShop"); }
    void notNearShop() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::notNearShop"); }
    void switchWeapon() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::switchWeapon"); }
    void walking() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::walking"); }
    RetailWeaponHud &weaponHud() override { retailWorldSessionReach("K11", "RetailPlayerHudPart::weaponHud"); }
    void showCash(bool) override { retailWorldSessionReach("K11", "RetailPlayerHudPart::showCash"); }
    void retroEffect(bool) override { retailWorldSessionReach("K11", "RetailPlayerHudPart::retroEffect"); }
};

struct StrictPlayerSoundPart : RetailPlayerSoundPart {
    void playSound(std::int32_t, bool) override { retailWorldSessionReach("K12", "RetailPlayerSoundPart::playSound"); }
    void stopSound(std::int32_t) override { retailWorldSessionReach("K12", "RetailPlayerSoundPart::stopSound"); }
};

struct StrictPlayerCombatSource : RetailPlayerCombatSource {
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
        retailWorldSessionReach("K05", "RetailPlayerCombatSource::playerCombat");
    }
};
