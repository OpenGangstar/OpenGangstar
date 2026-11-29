#include "retail_mission_production.h"

#include <cmath>
#include <stdexcept>

RetailMissionClock::RetailMissionClock(int32_t frameRate)
{
    if (frameRate <= 0) throw std::invalid_argument("RetailMissionClock needs a positive frame rate.");
    step = 1000.0 / frameRate;
}

std::vector<int32_t> RetailMissionClock::advance(double deltaMs)
{
    std::vector<int32_t> updates;
    if (deltaMs > 0) pending += deltaMs;
    while (pending >= step) {
        const auto before = std::floor(total);
        total += step;
        pending -= step;
        updates.push_back(static_cast<int32_t>(std::floor(total) - before));
    }
    return updates;
}

const RetailSprite* RetailMissionIntro::sprite() const
{
    if (name.empty()) return nullptr;
    const auto found = sprites.find(name);
    return found == sprites.end() ? nullptr : &found->second;
}

void RetailMissionIntro::load(const std::string& spriteName)
{
    if (sprites.find(spriteName) == sprites.end())
        throw RetailMissionError("Mission::start intro sprite " + spriteName + " is not loaded in production.");
    name = spriteName;
    // introAnimation.sprite = introSprite; Reset() (animation -1, frame 0, frameLimit 0, speed 1,
    // position 0; frameStep is kept); SetPosition(0, 0, 0).
    const auto frameStep = animation.frameStep;
    animation = RetailAnimObject{};
    animation.frameStep = frameStep;
    animation.frameLimit = 0;
}

const RetailSprite& RetailMissionIntro::requireSprite() const
{
    // The original dereferences introSprite; Mission::start always loads it before the first use.
    const auto* loaded = sprite();
    if (!loaded) throw RetailMissionError("introAnimation is used before Mission::start loaded introSprite.");
    return *loaded;
}

bool RetailMissionIntro::over() const
{
    return animation.isAnimOver(requireSprite());
}

void RetailMissionIntro::update()
{
    // AnimObject::UpdateFrame returns without a sprite or with a negative animation.
    if (const auto* loaded = sprite()) animation.update(*loaded);
}

std::optional<int32_t> RetailMissionIntro::drawnFrame() const
{
    const auto* loaded = sprite();
    if (!loaded || animation.animation < 0) return std::nullopt;
    return retailSpriteAnimationFrameAt(*loaded, animation.animation, static_cast<int32_t>(animation.frame));
}

std::optional<int32_t> RetailMenuTexts::id(int32_t slot) const
{
    const auto found = slots.find(slot);
    if (found == slots.end() || !found->second.byId) return std::nullopt;
    return found->second.id;
}

void RetailMissionManager::update(RetailMission& mission, RetailMissionHost& missionHost,
                                  RetailMissionManagerHost& world, int32_t elapsed)
{
    if (paused) return;

    if (!failureFlags) {
        const auto flags = world.playerFlags();
        if ((flags & 0x4000u) && !(flags & 0x2000u)) failureFlags |= 5;
        else if (mission.getState() == 6) failureFlags |= 1;
        else if (world.playerUnknown424()) failureFlags |= 2;
        if (failureFlags) world.enterFailure();
    } else {
        world.rewindRunningScripts();
        failureFlags = 0;
    }

    if (!failureFlags) mission.update(missionHost, elapsed);

    if (world.introAnimation() != -1 && !world.introAnimationOver()) world.updateIntroAnimation(elapsed);
    world.updateRevive(elapsed);
}

void retailFailureEnterMission(RetailMission& mission, RetailMissionHost& host)
{
    if (mission.getState() == 5) mission.idle(host);
    else mission.fail(host);
}
