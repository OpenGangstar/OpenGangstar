#include "world_host_mission.h"

#include "IFileStream.h"
#include "TouchScreenBase.h"
#include "../core/Rect.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_camera.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_save.h"
#include "retail_weapon_manager.h"
#include "world_host_hud.h"
#include "world_session.h"

#include <stdexcept>
#include <utility>

// ---------------------------------------------------------------- the session binding
namespace {
RetailPlayerObject &sessionPlayer(RetailWorldSession &session, const char *read)
{
    // PlayerTest::GetPlayer 0x300dc9 returns PlayerTest::s_player, NULL before world-load step 9.
    const auto &player = session.player();
    if (!player)
        throw std::logic_error(std::string(read) + " before GS3DStuff::load step 9 built the Player "
                                                   "(PlayerTest::GetPlayer is NULL; the original dereferences it).");
    return *player;
}
} // namespace

bool RetailWorldMissionSessionBinding::inCinematic() { return session().host().inCinematic(); }

// ScriptManager +0x14 is RetailScriptVm::ManagerState::commandCursor once loadScript built the Script
// table; before it the field holds the ScriptManager ctor's 0 (0x33cfd6), which skipBlockingCommands
// 0x33d035 (a Script command) is the only writer of.
bool RetailWorldMissionSessionBinding::blockingCommandsSkipped()
{
    return session().host().areBlockingCommandsSkipped();
}

void RetailWorldMissionSessionBinding::resetWantedLevel() { session().host().resetWantedLevel(); }

RetailPlayerWeaponState &RetailWorldMissionSessionBinding::playerWeaponWords()
{
    return sessionPlayer(session(), "PlayerTest::addCash").weaponState();
}

void RetailWorldMissionSessionBinding::clearPlayerPhotoTargets()
{
    sessionPlayer(session(), "PlayerTest::clearPhotoTargets").clearPhotoTargets();
}

std::int32_t RetailWorldMissionSessionBinding::playerAmbientSound()
{
    return sessionPlayer(session(), "PlayerTest::getAmbientSound").getAmbientSound();
}

std::array<float, 3> RetailWorldMissionSessionBinding::playerPosition()
{
    return sessionPlayer(session(), "PlayerTest GetPosition (mission condition)").getPosition();
}

// OG-321: MissionConditionStayWithin::evaluate 0x33820d's Player reads. +0xf0 is the Player's flags240
// (RetailDirectPlayerState::movementFlags); both getVehicle calls are PlayerTest::getVehicle 0x301231
// (RetailPlayerObject::getVehicle: the +0xc0 word through the K06/K20 vehicleObject owner), and the
// Vehicle's vt+0x30 GetPosition is RetailCharacterVehicle::getPosition.
std::uint32_t RetailWorldMissionSessionBinding::playerFlags240()
{
    return sessionPlayer(session(), "PlayerTest +0xf0 (MissionConditionStayWithin::evaluate 0x0033820d)")
        .movementState()
        .movementFlags;
}

bool RetailWorldMissionSessionBinding::playerHasVehicle()
{
    return sessionPlayer(session(), "PlayerTest::getVehicle 0x00301231 (MissionConditionStayWithin::evaluate)")
               .getVehicle() != nullptr;
}

std::array<float, 3> RetailWorldMissionSessionBinding::playerVehiclePosition()
{
    const auto vehicle =
        sessionPlayer(session(), "PlayerTest::getVehicle 0x00301231 (MissionConditionStayWithin::evaluate)").getVehicle();
    if (!vehicle)
        throw std::logic_error("MissionConditionStayWithin::evaluate 0x0033820d: PlayerTest::getVehicle 0x00301231 "
                               "(vt+0x1c) is NULL after the vt+0xbc test (the original dereferences it).");
    return vehicle->getPosition(); // Vehicle vt+0x30 GetPosition
}

RetailAchievementState &RetailWorldMissionSessionBinding::achievements() { return session().achievementState(); }

// ---------------------------------------------------------------- RetailWorldMissionHost
RetailWorldMissionHost::RetailWorldMissionHost(RetailWorldMissionOwners owners) : o(std::move(owners))
{
    if (!o.dependencies.screenDimensions)
        throw std::invalid_argument("RetailWorldMissionHost needs Application::GetScreenDimensions.");
    // OG-321: MissionConditionStayWithin::evaluate 0x33820d reads PlayerTest::GetPlayer itself.
    conditionList.bindPlayer(&o.session);
    conditionList.bindWorld(&conditionWorld);
}

void RetailWorldMissionHost::ConditionWorld::setMenuText(std::int32_t slot, const std::string *text)
{
    auto &kept = texts.at(static_cast<std::size_t>(slot - retailMissionTimerSlot));
    auto next = text ? std::make_unique<std::string>(*text) : nullptr;
    (void)o.menu.setText(slot, next ? next->c_str() : nullptr, nullptr);
    kept = std::move(next); // the MenuManager no longer points to the previous one
}

bool RetailWorldMissionHost::ConditionWorld::menuText(std::int32_t slot) { return o.menu.getText(slot) != nullptr; }

std::string RetailWorldMissionHost::ConditionWorld::gameString(std::int32_t id)
{
    const char *text = o.menu.renderFx().string(id);
    if (!text)
        throw std::logic_error("MissionConditionStayWithin::evaluate 0x3383ec: StringManager::getString of id " +
                               std::to_string(id) + " is NULL.");
    return text;
}

void RetailWorldMissionHost::ConditionWorld::clearPhotoTargets() { o.session.clearPlayerPhotoTargets(); }

RetailWorldMissionHost::~RetailWorldMissionHost() = default;

// Mission::start 0x336412 / end 0x336974 / fail: `strb #0, [bIsInCutscene]`.
void RetailWorldMissionHost::clearInCutscene() { o.inCutscene = false; }

// Mission::start 0x336414..0x336424: SaveGame::SaveGame, GetDefaultFilename, SampleAndSave; the result
// is not read. SampleAndSave writes nothing while no game is loaded (retailSampleAndSave).
void RetailWorldMissionHost::sampleAndSave()
{
    RetailSaveGame game(o.files, o.dependencies.saveSource);
    (void)game.sampleAndSave();
}

// MenuManager::getInstance()->setText(slot, id, NULL) 0x2e564d; the result is not read.
void RetailWorldMissionHost::setText(std::int32_t slot, std::int32_t textId)
{
    (void)o.menu.setText(slot, textId, nullptr);
}

void RetailWorldMissionHost::setTouchScreenInputs(bool enabled) { o.camera.setTouchScreenInputs(enabled); }

// Mission::start 0x336468..0x3364be, the branch taken when the record's sprite name differs from
// Mission +0x7c (RetailMission::start compares the name and calls this with the new one).
void RetailWorldMissionHost::loadIntroSprite(const std::string &name)
{
    // delete introSprite (vt+4); new ASprite(name) 0x349ac1 reads the resource through CResFileManager.
    sprite.reset();
    spriteName.clear();
    const std::unique_ptr<IFileStream> file(o.files.openResource(name.c_str()));
    if (!file)
        throw std::runtime_error("ASprite(\"" + name + "\") 0x349ac1: the resource does not open.");
    sprite = std::make_unique<RetailSprite>(readRetailSprite(*file));
    spriteName = name;
    // MakeImage(0, 0) 0x3497b5 and the +0x21 store are the ASprite's GL image state (palette 0
    // textures); natively the renderer presenting takeDraws() builds the images from introSprite().
    // introAnimation.sprite (+0x48) = introSprite; AnimObject::Reset 0x34934d: +0x10 = -1, +4/+8/+0xc/
    // +0x14 = 0, +0x1c = 1.0f, +0x18 = 0, +0x20 = 0 (+0x24 frameStep and +0x28 sprite are kept).
    const float frameStep = animation.frameStep;
    animation = RetailAnimObject{};
    animation.frameStep = frameStep;
    // AnimObject::SetPosition(0, 0, 0) 0x3493c1.
    animation.x = animation.y = animation.z = 0.0f;
}

void RetailWorldMissionHost::setIntroAnimation(std::int32_t id) { animation.setAnim(id); }
void RetailWorldMissionHost::restartIntroAnimation() { animation.frame = 0.0f; } // +0x14 = 0.0f
std::int32_t RetailWorldMissionHost::introAnimation() { return animation.animation; }

// AnimObject::IsAnimOver 0x349445 reads ASprite::GetAnimDuration of +0x28 without a NULL test.
bool RetailWorldMissionHost::introAnimationOver()
{
    if (!sprite)
        throw std::logic_error("AnimObject::IsAnimOver 0x349445 of the intro animation before Mission::start "
                               "loaded introSprite (the original dereferences NULL).");
    return animation.isAnimOver(*sprite);
}

// AnimObject::Update 0x349639 is UpdateFrame 0x3495b1 (elapsed is not read), which returns without a
// sprite or with a negative animation (RetailAnimObject::update tests the latter).
void RetailWorldMissionHost::updateIntroAnimation(std::int32_t)
{
    if (sprite)
        animation.update(*sprite);
}

// AnimObject::Draw 0x34950d: nothing without a sprite (+0x28) or with a negative animation.
void RetailWorldMissionHost::drawIntroAnimation()
{
    RetailMissionOverlayDraw draw;
    draw.op = RetailMissionOverlayDraw::Op::introFrame;
    if (sprite)
        animation.draw(*sprite, draw.commands);
    draws.push_back(std::move(draw));
}

void RetailWorldMissionHost::soundStop(std::int32_t sound) { o.dependencies.sound.stop(sound); }
void RetailWorldMissionHost::playPriorityAudio(std::int32_t sound) { o.dependencies.sound.playPriorityAudio(sound); }
void RetailWorldMissionHost::playSound(std::int32_t sound, bool loop) { o.dependencies.sound.play(sound, loop); }
void RetailWorldMissionHost::unloadAllSounds() { o.dependencies.sound.unloadAllSounds(); }

bool RetailWorldMissionHost::hudVisible() { return o.hud.isVisible(); }
void RetailWorldMissionHost::hideHud() { o.hud.hide(); }
void RetailWorldMissionHost::showHud() { o.hud.show(); }

void RetailWorldMissionHost::resetWantedLevel() { o.session.resetWantedLevel(); }

// ScriptManager::checkScreenPress 0x33f4c9: GetScreenDimensions(w, h); +0x18 = touchScreen->
// isRegionPressed(rect<float>(0, 0, (float)w, (float)h)) (vt+0x34); touchScreen->clear(); return +0x18.
bool RetailWorldMissionHost::screenPressed()
{
    const auto [width, height] = screenDimensions();
    const irr::core::rect<float> screen(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    screenPress = o.touchScreen.isRegionPressed(screen);
    o.touchScreen.clear(); // TouchScreenBase::clear 0x34c399
    return screenPress;
}

bool RetailWorldMissionHost::blockingCommandsSkipped() { return o.session.blockingCommandsSkipped(); }
bool RetailWorldMissionHost::inCinematic() { return o.session.inCinematic(); }

// Mission::end 0x3369e2 / Mission::fail 0x335dd4: GetPlayer()->clearPhotoTargets() (PlayerTest::
// clearPhotoTargets 0x301061, owned by RetailPlayerObject::clearPhotoTargets).
void RetailWorldMissionHost::clearPhotoTargets() { o.session.clearPlayerPhotoTargets(); }

// PlayerTest::addCash 0x301389: `if (+0x1a0 && amount <= 0) return;` CHudManager +0xb4
// Reward::setMessage(amount, duration); +0x1a4 += amount (wrapping).
void RetailWorldMissionHost::addCash(std::int32_t amount, std::int32_t durationMs)
{
    auto &words = o.session.playerWeaponWords();
    if (words.richAsCroesus && amount <= 0)
        return;
    o.dependencies.reward.setMessage(o.dependencies.rewardHost, amount, durationMs);
    words.cash = static_cast<std::int32_t>(static_cast<std::uint32_t>(words.cash) + static_cast<std::uint32_t>(amount));
}

void RetailWorldMissionHost::recordMissionCash(std::int32_t amount) { o.session.achievements().recordMissionCash(amount); }
void RetailWorldMissionHost::recordMissionEnded() { o.session.achievements().recordMissionEnded(); }
std::int32_t RetailWorldMissionHost::ambientSound() { return o.session.playerAmbientSound(); }

// IMissionCondition::evaluate (vt+8): the condition objects read ScriptManager::isInCinematic, the
// Player's position and their target's state at the evaluate.
bool RetailWorldMissionHost::evaluateCondition(std::int32_t index, std::int32_t elapsed)
{
    RetailMissionConditionSlots::Frame frame;
    frame.cinematic = o.session.inCinematic();
    frame.playerPosition = o.session.playerPosition();
    auto &targets = o.dependencies.targets;
    frame.findTarget = [&targets](std::string_view name) { return targets.target(name); };
    slots.setFrame(std::move(frame));
    return slots.evaluate(index, elapsed);
}

std::int32_t RetailWorldMissionHost::conditionCause(std::int32_t index) { return slots.cause(index); }
void RetailWorldMissionHost::drawCondition(std::int32_t index) { slots.draw(index); }
void RetailWorldMissionHost::deleteCondition(std::int32_t index) { slots.remove(index); }

std::array<std::int32_t, 2> RetailWorldMissionHost::screenDimensions() { return o.dependencies.screenDimensions(); }

void RetailWorldMissionHost::drawRectangle(std::uint8_t alpha, std::int32_t width, std::int32_t height)
{
    RetailMissionOverlayDraw draw;
    draw.op = RetailMissionOverlayDraw::Op::rectangle;
    draw.alpha = alpha;
    draw.width = width;
    draw.height = height;
    draws.push_back(std::move(draw));
}

std::vector<RetailMissionOverlayDraw> RetailWorldMissionHost::takeDraws() { return std::exchange(draws, {}); }
