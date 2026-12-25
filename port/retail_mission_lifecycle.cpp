#include "retail_mission_lifecycle.h"

#include "retail_libgcc.h"

#include <utility>

// ---- Mission (Mission.cpp) ----

void RetailMission::load(std::vector<CityMissionDefinition> records)
{
    // Mission::load: missionCount = ReadInt(); then one Structs::Mission::Read per size-prefixed
    // record (the reader is loadCityMissions). The array is allocated only for a positive count.
    missions = std::move(records);
}

const CityMissionDefinition* RetailMission::mission(int32_t index) const
{
    if (index < 0 || index >= missionCount()) return nullptr;
    return &missions[static_cast<size_t>(index)];
}

const CityMissionDefinition& RetailMission::current() const
{
    // missions[currentMissionId]: the original indexes the array without a check.
    if (currentMissionId < 0 || currentMissionId >= missionCount())
        throw RetailMissionError("Mission reads missions[" + std::to_string(currentMissionId) +
                                 "] outside the loaded records.");
    return missions[static_cast<size_t>(currentMissionId)];
}

void RetailMission::hudMessage(int32_t id, int32_t duration, int32_t slot)
{
    text.hud = {id, duration, slot};
    ++text.hudRequests;
}

void RetailMission::hudClear(bool clearAnimation)
{
    text.hudClearAnimation = clearAnimation;
    ++text.hudClears;
}

bool RetailMission::registerCondition()
{
    if (conditionCount >= 8) return false;
    ++conditionCount;
    return true;
}

void RetailMission::clearConditions(RetailMissionHost& host)
{
    for (int32_t i = 0; i < conditionCount; ++i) host.deleteCondition(i);
    conditionCount = 0;
}

namespace {
void requireConditionSlots(const RetailMission& mission, const RetailMissionConditions& conditions, const char* after)
{
    if (static_cast<size_t>(mission.registeredConditions()) != conditions.size())
        throw RetailMissionError(std::string("Mission holds ") + std::to_string(mission.registeredConditions()) +
                                 " conditions but the condition list holds " + std::to_string(conditions.size()) +
                                 " after " + after + ".");
}
} // namespace

bool retailMissionRegisterCondition(RetailMission& mission, RetailMissionConditions& conditions,
                                    const CityScriptCommand& command)
{
    requireConditionSlots(mission, conditions, "a previous condition change");
    if (!mission.registerCondition()) return false;
    if (command.opcode == 68 || !conditions.apply(command))
        throw RetailMissionError("Mission::registerCondition received opcode " + std::to_string(command.opcode) +
                                 ", which is not a mission condition.");
    requireConditionSlots(mission, conditions, "Mission::registerCondition");
    return true;
}

bool retailMissionRegisterCondition(RetailMission& mission, RetailMissionConditions& conditions,
                                    RetailMissionCondition condition, std::string target, int32_t failureCause,
                                    std::function<void()> destructor)
{
    requireConditionSlots(mission, conditions, "a previous condition change");
    if (!mission.registerCondition()) return false;
    conditions.add(std::move(condition), std::move(target), failureCause, std::move(destructor));
    requireConditionSlots(mission, conditions, "Mission::registerCondition");
    return true;
}

void retailMissionClearConditions(RetailMission& mission, RetailMissionHost& host,
                                  const RetailMissionConditions& conditions)
{
    requireConditionSlots(mission, conditions, "a previous condition change");
    mission.clearConditions(host);
    requireConditionSlots(mission, conditions, "Mission::clearConditions");
}

void RetailMission::message(RetailMissionHost& host, int32_t id)
{
    retailMissionMessage(text, id, [&] { host.playSound(224, false); });
}

bool RetailMission::objective(RetailMissionHost& host, int32_t id, bool silent)
{
    text.lastObjectiveText = id;
    if (!silent) message(host, id);
    return true;
}

void RetailMission::idle(RetailMissionHost& host)
{
    currentMissionId = -1;
    text.unknown8 = 0;
    text.unknown12 = 0;
    setTextToPrint(-1);
    clearConditions(host);
    host.setText(10, -1);
    host.setText(9, -1);
    hudClear(true);
    state = 0;
}

void RetailMission::fail(RetailMissionHost& host)
{
    host.clearInCutscene();
    if (currentMissionId >= 0 && state == 4) {
        text.unknown8 = 0;
        text.unknown12 = 0;
        ++failures;
        state = 6;
        setTextToPrint(-1);
        clearConditions(host);
        host.clearPhotoTargets();
        host.resetWantedLevel();
    }
    host.unloadAllSounds();
}

bool RetailMission::end(RetailMissionHost& host)
{
    host.clearInCutscene();
    if (currentMissionId < 0) return false;
    host.unloadAllSounds();
    clearConditions(host);
    text.unknown8 = 3000;
    text.unknown12 = 3000;
    const auto& record = current();
    setTextToPrint(record.completionTextId);
    hudMessage(text.currentMessage, text.unknown12, 9);
    host.addCash(record.cashReward, text.unknown12);
    host.recordMissionCash(record.cashReward);
    host.clearPhotoTargets();
    state = 5;
    host.soundStop(14);
    host.playPriorityAudio(25);
    host.playSound(host.ambientSound(), true);
    host.recordMissionEnded();
    host.resetWantedLevel();
    return true;
}

namespace {
// unknown8 * 255 / unknown12: (x << 8) - x in 32-bit wrapping arithmetic, then __aeabi_idiv.
int32_t fadeAlpha(int32_t timer, int32_t duration)
{
    const auto scaled = static_cast<int32_t>(static_cast<uint32_t>(timer) * 255u);
    return static_cast<int32_t>(static_cast<int64_t>(scaled) / duration);
}
}

void RetailMission::draw(RetailMissionHost& host)
{
    const auto [width, height] = host.screenDimensions();
    switch (state) {
    case 1: {
        int32_t alpha = text.unknown12 > 0 ? fadeAlpha(text.unknown8, text.unknown12) : 255;
        if (unknown16 == 1) alpha = 255 - alpha;
        host.drawRectangle(static_cast<uint8_t>(alpha), width, height);
        break;
    }
    case 3: {
        // __aeabi_idiv without a zero test; state 3 always holds unknown12 = 1000.
        if (text.unknown12 == 0) throw RetailMissionError("Mission::draw divides by unknown12 = 0 in state 3.");
        int32_t alpha = fadeAlpha(text.unknown8, text.unknown12);
        if (unknown16 == 1) alpha = 255 - alpha;
        host.drawRectangle(static_cast<uint8_t>(alpha), width, height);
        break;
    }
    case 2:
        if (host.introAnimation() != -1) {
            host.drawRectangle(255, width, height);
            host.drawIntroAnimation();
        }
        break;
    case 5:
        host.setText(10, 0x3049);
        break;
    default:
        for (int32_t i = 0; i < conditionCount; ++i) host.drawCondition(i);
        break;
    }
}

bool RetailMission::start(RetailMissionHost& host, int32_t id, int32_t duration)
{
    if (id < 0 || id >= missionCount()) return false;
    host.clearInCutscene();
    host.sampleAndSave();
    host.setText(9, -1);
    lastFailureCause = -1;
    state = 1;
    currentMissionId = id;
    text.lastObjectiveText = -1;
    host.setTouchScreenInputs(false);
    const auto& record = current();
    if (introSpriteName != record.sprite) {
        introSpriteName = record.sprite; // strcpy into the 64-byte name
        host.loadIntroSprite(introSpriteName);
    }
    host.setIntroAnimation(record.field0);
    text.unknown8 = duration;
    text.unknown12 = duration;
    if (duration == -1) {
        setTextToPrint(record.field28);
        if (!skipFade) {
            text.unknown8 = 500;
            text.unknown12 = 500;
            unknown16 = 1;
        } else {
            skipFade = false;
            text.unknown8 = 3000;
            text.unknown12 = 3000;
            hudMessage(text.currentMessage, -1, 11);
            state = 2;
        }
    }
    host.restartIntroAnimation();
    host.soundStop(25);
    host.playPriorityAudio(14);
    hudWasVisible = host.hudVisible();
    if (hudWasVisible) host.hideHud();
    host.resetWantedLevel();
    return true;
}

void RetailMission::update(RetailMissionHost& host, int32_t elapsed)
{
    auto& unknown8 = text.unknown8;
    auto& unknown12 = text.unknown12;
    if (unknown8 > 0) unknown8 -= elapsed;

    switch (state) {
    case 1:
        if (unknown8 <= 0 || host.blockingCommandsSkipped()) {
            unknown12 = unknown8 = 3000;
            hudMessage(text.currentMessage, -1, 11);
            state = 2;
        }
        break;
    case 2:
        if (host.introAnimation() != -1 && !host.introAnimationOver()) host.updateIntroAnimation(elapsed);
        if (host.screenPressed() || host.blockingCommandsSkipped() || unknown12 <= 0 || unknown8 <= 0) {
            unknown12 = unknown8 = 1000;
            state = 3;
            unknown16 = 0;
            if (host.blockingCommandsSkipped()) {
                state = 4;
                unknown12 = unknown8 = 0;
                host.setTouchScreenInputs(true);
                if (hudWasVisible && !host.inCinematic()) host.showHud();
            }
            setTextToPrint(-1);
            hudClear(false);
        }
        break;
    case 3:
        if (unknown8 <= 0 || host.blockingCommandsSkipped()) {
            unknown12 = unknown8 = 0;
            state = 4;
            host.setTouchScreenInputs(true);
            if (hudWasVisible && !host.inCinematic()) host.showHud();
            hudClear(true);
        }
        break;
    case 4:
        for (int32_t i = 0; i < conditionCount; ++i) {
            if (!host.evaluateCondition(i, elapsed)) {
                lastFailureCause = host.conditionCause(i);
                fail(host);
                setTextToPrint(-1); // goto clearText
                return;
            }
        }
        break;
    case 5:
        if (unknown12 <= 0 || unknown8 <= 0 || host.blockingCommandsSkipped()) {
            state = 0;
            currentMissionId = -1;
            setTextToPrint(-1);
            host.setText(10, -1);
        }
        break;
    }

    if (text.currentMessage >= 0 && (unknown12 <= 0 || unknown8 <= 0)) setTextToPrint(-1);
}

RetailMission::Fields RetailMission::fields() const
{
    return {currentMissionId, unknown16, state, conditionCount, lastFailureCause, failures,
            hudWasVisible, skipFade, introSpriteName};
}

void RetailMission::setFields(const Fields& value)
{
    currentMissionId = value.currentMissionId;
    unknown16 = value.unknown16;
    state = value.state;
    conditionCount = value.conditionCount;
    lastFailureCause = value.lastFailureCause;
    failures = value.failures;
    hudWasVisible = value.hudWasVisible;
    skipFade = value.skipFade;
    introSpriteName = value.introSpriteName;
}

// ---- Checkpoint (Checkpoint.cpp) ----

void RetailCheckpoint::update(RetailCheckpointHost& host, int32_t elapsed)
{
    // The retail code calls GetPosition twice and uses only the second result.
    (void)host.position();
    const auto position = host.position();
    const auto camera = host.cameraPosition();
    const float dx = position[0] - camera[0];
    const float dy = position[1] - camera[1];
    const float dz = position[2] - camera[2];
    const float xy = dx * dx + dy * dy;
    const float distanceSquared = xy + dz * dz;
    constexpr float visibilityDistanceSquared = 100000000.0f;
    if (flags & 2u) {
        if (distanceSquared > visibilityDistanceSquared) host.hide();
    } else if (distanceSquared <= visibilityDistanceSquared) {
        host.show();
    }
    host.levelObjectUpdate(elapsed);
}

void RetailCheckpoint::show(RetailCheckpointHost& host)
{
    if (host.hasSceneNodePool()) host.grabSceneNode();
    flags |= 2;
    host.removeFromObjectList();
    host.addToGameObjects(0);
}

void RetailCheckpoint::hide(RetailCheckpointHost& host)
{
    if (host.hasSceneNodePool()) host.dropSceneNode();
    flags &= ~2u;
    host.removeFromObjectList();
    host.addToGameObjects(1);
}

void RetailCheckpoint::enable(RetailCheckpointHost& host, bool& tutoCallContact)
{
    host.levelObjectEnable();
    if (host.tutorialsEnabled() && host.metatype() == 26 && host.missionFailureCount() > 0 &&
        !tutoCallContact && !host.inCinematic()) {
        tutoCallContact = true;
        host.setTutorialIds(0x307e, 0x307f);
        if (host.menuDepth() > 0) host.menuPopAll();
        host.menuPushTutorial();
    }
}

// ---- Reward (Reward.cpp) ----

void RetailReward::setAnim(RetailRewardHost& host, int32_t id)
{
    currentAnimation = id;
    host.setAnimation(id);
}

void RetailReward::setMessage(RetailRewardHost& host, int32_t amount, int32_t duration)
{
    if (amount > 0) {
        timer = duration;
        setAnim(host, rewardAnimation);
        host.setCash(amount);
        active = true;
    }
}

void RetailReward::update(RetailRewardHost& host, double elapsed)
{
    if (host.inCinematic()) return;
    if (countingDown) {
        // timer -= elapsed: __aeabi_i2d, __aeabi_dsub, __aeabi_d2iz 0x32ae0a (retail_libgcc.h).
        timer = retailD2iz(static_cast<double>(timer) - elapsed);
        if (timer <= 0) {
            host.hideCash();
            active = false;
            setAnim(host, -1);
            countingDown = false;
        }
    } else if (currentAnimation == rewardAnimation) {
        host.updateAnimation(retailD2iz(elapsed)); // __aeabi_d2iz 0x32ae24
        if (host.animationOver()) {
            host.showCash();
            countingDown = true;
        }
    }
}

// ---- Revive (Revive.cpp) ----

RetailRevive::RetailRevive(RetailReviveHost& host, RetailMissionTextState& text, bool busted)
    : busted(busted), text(text)
{
    int32_t amount = 200;
    if (busted) amount = (host.wantedLevel() + 1) * 50;
    if (amount > host.playerCash()) amount = host.playerCash();
    penalty = amount;
    host.setCash(amount);
    host.placeCash();
    host.subCash(amount);
    state = 2;
}

bool RetailRevive::update(RetailReviveHost& host, int32_t elapsed)
{
    using A = RetailReviveHost::Animation;
    if (cashAnimationTime > 0) cashAnimationTime -= elapsed;

    switch (state) {
    case 0:
        state = 2;
        return false;
    case 2: {
        if (host.skipButtonVisible()) host.hideSkipButton();
        if (host.scriptState(17) == 2) {
            state = 4;
            return false;
        }
        if (busted) {
            if (host.scriptState(90) == 2) return false;
            host.lockSwitchWeapon();
        } else {
            // findScript(91) is called before the weapon calls; its state is read after them.
            host.lockAllWeapons();
            host.switchHudWeapon();
            host.clearContextArmor();
            if (host.scriptState(91) == 2) return false;
        }
        host.setAnimation(A::cashLost, 12);
        host.setAnimation(A::cashRemaining, 13);
        state = 3;
        return false;
    }
    case 3: {
        const int32_t remaining = host.cash();
        if (host.animation(A::cashLost) == 12 && !host.animationOver(A::cashLost)) {
            if (host.animation(A::cashRemaining) == 13 && !host.animationOver(A::cashRemaining))
                host.updateAnimation(A::cashRemaining, elapsed);
            host.updateAnimation(A::cashLost, elapsed);
            if (host.animationOver(A::cashLost)) {
                cashAnimationTime = 2000;
                text.hud = {busted ? 0x305e : 0x305b, cashAnimationTime, 9};
                ++text.hudRequests;
                host.showCash();
            }
        } else if (host.animation(A::cashLost) == 14 && !host.animationOver(A::cashLost)) {
            host.updateAnimation(A::cashLost, elapsed);
            if (host.animationOver(A::cashLost)) goto finish;
        } else if (cashAnimationTime <= 0) {
            host.clearTextString(9);
            host.setAnimation(A::cashLost, 14);
        }
        if (remaining != 0) return false;
    finish:
        host.unlockSwitchWeapon();
        if (busted && host.keepWeaponsCost() > 0) {
            const int32_t cost = host.keepWeaponsCost();
            if (host.richAsCroesus() || host.playerCash() >= cost) {
                host.pushBustedMenu();
                return true;
            }
        }
        break;
    }
    case 4:
        host.setPlayerCash(0);
        break;
    default:
        return false;
    }

    host.lockAllWeapons();
    host.clearContextArmor();
    return true;
}
