#include "world_host_script_manager.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "TouchScreenBase.h"
#include "../core/Rect.h"
#include "retail_achievements.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "world_host_hud.h"
#include "world_host_spawn.h"
#include "world_session.h"

#include <stdexcept>
#include <string>
#include <utility>

// ---------------------------------------------------------------- ScriptManager::setup sprites
const char *retailScriptManagerHudSpritePath(std::int32_t windowWidth)
{
    // 0x33eafc: ldr sWindowWidth; cmp #800 (0xc8 << 2); ble -> "./cinematics_hud_2.bsprite".
    return windowWidth > 800 ? "./cinematics_hud.bsprite" : "./cinematics_hud_2.bsprite";
}

namespace {
RetailSprite readSetupSprite(FileSystemBase &files, const char *name)
{
    // new ASprite(name) 0x349ac1 reads the resource through CResFileManager.
    const std::unique_ptr<IFileStream> file(files.openResource(name));
    if (!file)
        throw std::runtime_error(std::string("ASprite(\"") + name + "\") 0x349ac1 (ScriptManager::setup 0x33ea88): "
                                                                "the resource does not open.");
    return readRetailSprite(*file);
}

// AnimObject::IsAnimOver 0x349445 over the AnimObject's sprite. ASprite::GetAnimDuration 0x349d81 indexes
// the animation table without a bound; RetailAnimObject::isAnimOver covers the table's ids. Animation -1
// reads the 12 bytes before the table (header comment): the parts table's last 12 bytes, whose first
// int16 (parts[n - 2] +4, its y) is the record's frame count. A count <= 0 is a duration of 0, which
// IsAnimOver answers false (`cmp r0, #1; ble`).
bool animationOver(const RetailAnimObject &animation, const RetailSprite &sprite, const char *object)
{
    if (animation.animation != -1)
        return animation.isAnimOver(sprite);
    const auto parts = sprite.parts.size();
    if (parts < 2)
        throw std::logic_error(std::string("AnimObject::IsAnimOver 0x349445 (") + object +
                               ") on animation -1 reads before the parts table (not reproduced).");
    if (sprite.parts[parts - 2].y <= 0)
        return false;
    throw std::logic_error(std::string("AnimObject::IsAnimOver 0x349445 (") + object +
                           ") on animation -1 reads animation frames the -1 record selects (not reproduced).");
}

[[noreturn]] void unowned(const char *method, const char *callee)
{
    throw std::logic_error(std::string("RetailScriptManagerHost::") + method + ": " + callee + " has no native owner.");
}
} // namespace

RetailScriptManagerSprites loadRetailScriptManagerSprites(FileSystemBase &files, std::int32_t windowWidth)
{
    RetailScriptManagerSprites sprites;
    sprites.intro = readSetupSprite(files, "./intro.bsprite");
    sprites.cinematicsHud = readSetupSprite(files, retailScriptManagerHudSpritePath(windowWidth));
    sprites.cinematicsChar = readSetupSprite(files, "./cinematics_char.bsprite");
    return sprites;
}

// ---------------------------------------------------------------- the session binding
RetailPlayerObject &RetailWorldScriptManagerSessionBinding::player(const char *read)
{
    // PlayerTest::GetPlayer 0x300dc9 returns PlayerTest::s_player, NULL before world-load step 9.
    if (auto *p = session().player().get())
        return *p;
    throw std::logic_error(std::string(read) + " before GS3DStuff::load step 9 built the Player (PlayerTest::GetPlayer "
                                               "is NULL; the original dereferences it).");
}

std::int32_t RetailWorldScriptManagerSessionBinding::cinematicState() { return session().host().cinematicState(); }
RetailMission *RetailWorldScriptManagerSessionBinding::mission() { return session().host().mission(); }
RetailAchievementState &RetailWorldScriptManagerSessionBinding::achievements() { return session().achievementState(); }

std::uint32_t RetailWorldScriptManagerSessionBinding::playerFlags240()
{
    return player("PlayerTest +0xf0 (ScriptManager::update)").movementState().movementFlags;
}
bool RetailWorldScriptManagerSessionBinding::playerByte424()
{
    return player("PlayerTest +0x1a8 (ScriptManager::update)").unknown424;
}
bool RetailWorldScriptManagerSessionBinding::playerFlag383()
{
    return player("PlayerTest +0x17f (ScriptManager::update)").flag383;
}

// 0x33f97a: GetPlayer()->getVehicle() (vt+0x1c); the Vehicle's +0x1a8 word (Vehicle::Load 0x30ff6c stores
// Structs::Car +0x50 there: RetailVehicle::Tuning::vehicleIndex).
std::optional<std::int32_t> RetailWorldScriptManagerSessionBinding::playerVehicleIndex()
{
    const auto seat = player("PlayerTest::getVehicle 0x301231 (ScriptManager::update)").getVehicle();
    if (!seat)
        return std::nullopt;
    return seats.vehicle(*seat).tuning().vehicleIndex;
}

// ---------------------------------------------------------------- RetailWorldScriptManagerHost
RetailWorldScriptManagerHost::RetailWorldScriptManagerHost(RetailWorldScriptManagerOwners owners,
                                                           RetailScriptManagerSprites sprites)
    : o(owners), setupSprites(std::move(sprites))
{
    // setup 0x33ebac..0x33ebca: new VirtualButton(+0x20, 1, EvVButton::ButtonType 0x12, false) 0x32c4d1,
    // then vt+0xc (HudElement::hide 0x325dfd).
    skip = std::make_unique<RetailVirtualButton>(setupSprites.cinematicsHud, 1, 0x12, false, o.touchScreen, o.events);
    skip->hide();
}

RetailWorldScriptManagerHost::~RetailWorldScriptManagerHost() = default;

RetailMission &RetailWorldScriptManagerHost::mission(const char *read)
{
    // ScriptManager +0x3c is NULL until loadMissions (step 11) creates the Mission.
    if (auto *m = o.session.mission())
        return *m;
    throw std::logic_error(std::string(read) + " before ScriptManager::loadMissions 0x33e91d created the Mission "
                                               "(ScriptManager +0x3c is NULL; the original dereferences it).");
}

// +0x34 AnimObject.
std::int32_t RetailWorldScriptManagerHost::vehicleNameAnimation() { return vehicleName.animation; }
bool RetailWorldScriptManagerHost::vehicleNameAnimationOver()
{
    return animationOver(vehicleName, o.hudSprite, "ScriptManager +0x34");
}
// AnimObject vt+0 Update(int) 0x349639 = UpdateFrame 0x3495b1 (the elapsed time is not read).
void RetailWorldScriptManagerHost::updateVehicleNameAnimation(std::int32_t) { vehicleName.update(o.hudSprite); }
void RetailWorldScriptManagerHost::setVehicleNameAnimation(std::int32_t animation) { vehicleName.setAnim(animation); }

// MenuManager::setText(slot, id, NULL) 0x2e564d; the result is not read.
void RetailWorldScriptManagerHost::setText(std::int32_t slot, std::int32_t id) { (void)o.menu.setText(slot, id, nullptr); }
std::int32_t RetailWorldScriptManagerHost::textId(std::int32_t slot) { return o.menu.getTextId(slot); }

std::optional<std::int32_t> RetailWorldScriptManagerHost::playerVehicleNameText() { return o.session.playerVehicleIndex(); }

std::int32_t RetailWorldScriptManagerHost::cinematicState() { return o.session.cinematicState(); }

// 0x33f8c0: strb #1, [bIsInCutscene].
void RetailWorldScriptManagerHost::setInCutscene() { o.inCutscene = true; }

// 0x33f8ca: skipButton (+0x48) vt+8 update(0.0).
void RetailWorldScriptManagerHost::updateSkipButton() { skip->update(0.0); }

// 0x33f8d6: Application +0x2c TouchScreen vt+0x38 getTouchIDInitiatedInRegion(skipButton->getTouchRegion()).
bool RetailWorldScriptManagerHost::skipButtonTouched()
{
    const auto &region = skip->touchRegion;
    const irr::core::rect<float> rect(region[0], region[1], region[2], region[3]);
    return o.touchScreen.getTouchIDInitiatedInRegion(rect) != -1;
}

// ScriptManager::checkScreenPress 0x33f4c9 (its stored +0x18 result is not read by update).
void RetailWorldScriptManagerHost::checkScreenPress() { (void)o.missionHost.screenPressed(); }

// +0x2c AnimObject: SetAnim(id, 0) 0x349401 is SetAnim(id) then +0x18 = 0.
void RetailWorldScriptManagerHost::setBarsAnimation(std::int32_t animation)
{
    bars.setAnim(animation);
    bars.frameLimit = 0;
}
std::int32_t RetailWorldScriptManagerHost::barsAnimation() { return bars.animation; }
bool RetailWorldScriptManagerHost::barsAnimationOver()
{
    return animationOver(bars, setupSprites.cinematicsHud, "ScriptManager +0x2c cinematicBars");
}
void RetailWorldScriptManagerHost::updateBars(std::int32_t) { bars.update(setupSprites.cinematicsHud); }

void RetailWorldScriptManagerHost::setManagerState(std::int32_t state)
{
    // 0x33f1fa..0x33f206: ldr r3, [r0, #0x10]; cmp r3, r10; beq return. An unchanged state does nothing.
    if (state == o.session.cinematicState())
        return;
    unowned("setManagerState", "ScriptManager::setState 0x33f1ed (HUD, skip button, camera, controls, wanted "
                               "level, spawn and Player statements over ScriptManager +0x10)");
}

std::uint32_t RetailWorldScriptManagerHost::playerFlags() { return o.session.playerFlags240(); }
bool RetailWorldScriptManagerHost::playerUnknown424() { return o.session.playerByte424(); }

std::int32_t RetailWorldScriptManagerHost::missionState()
{
    return mission("Mission::getState 0x335c99 (ScriptManager::update)").getState();
}

void RetailWorldScriptManagerHost::enterFailure()
{
    // 0x33f5ea: ScriptManager::getInstance()->setState(0) is the first statement; popAll(false),
    // Mission::idle, Explosion::s_cameraShakeTimer = 0, setText(2, -1), hideDialogArrow, +0x38
    // SetAnim(-1) and StateMachine::pushState<GSFailure> follow it. setState(0) returns at once while
    // ScriptManager +0x10 is 0, but the sequence always ends in pushState<GSFailure>, and GSFailure is not
    // ported (the OG-249 state machine has no GSFailure state). The throw comes before any statement runs.
    unowned("enterFailure", "ScriptManager::setState 0x33f1ed (the failure sequence's first call, when "
                            "ScriptManager +0x10 != 0) and StateMachine::pushState<GSFailure> 0x33e775 (its last; "
                            "GSFailure is not ported)");
}

void RetailWorldScriptManagerHost::missionUpdate(std::int32_t elapsed)
{
    mission("Mission::update 0x3365f1 (ScriptManager::update)").update(o.missionHost, elapsed);
}

bool RetailWorldScriptManagerHost::hasNewCompletedAchievements()
{
    return o.session.achievements().hasNewCompletedAchievements();
}

void RetailWorldScriptManagerHost::showNextAchievement()
{
    // 0x33f848: popCompletedAchievement, then MenuManager +0x1a4 widgets[10] (when +0x1a8 > 10),
    // getState("Achievement") + Menus::Achievement::SetAchievement 0x2e7d51, widget vt+4 Show / vt+0x18
    // UpdateLocalization, SoundManager playEx(217) with +0x8c set, resetWidgetVisibility. The widget
    // table has no native owner; nothing runs (the pop would otherwise be lost).
    unowned("showNextAchievement", "MenuManager +0x1a4 widgets[10] (Menus::Achievement::SetAchievement 0x2e7d51, "
                                   "MenuWidget Show / UpdateLocalization)");
}

void RetailWorldScriptManagerHost::hideAchievement()
{
    unowned("hideAchievement", "MenuManager +0x1a4 widgets[10] vt+8 Hide(true)");
}

bool RetailWorldScriptManagerHost::tutorialsEnabled() { return tutorials; }
std::int32_t RetailWorldScriptManagerHost::menuDepth() { return o.menu.getDepth(); }

bool RetailWorldScriptManagerHost::hudMessageDisplayed()
{
    // CHudManager::isAnyMessageDisplayed 0x2e7639: +0xb0 first, then +0xac.
    const auto &hud = o.hud.hud();
    return hud.message176.isDisplayed() || hud.message172.isDisplayed();
}

bool RetailWorldScriptManagerHost::playerFlag383() { return o.session.playerFlag383(); }
bool RetailWorldScriptManagerHost::hudWeaponVisible() { return o.hud.isWeaponVisible(); }

void RetailWorldScriptManagerHost::showWeaponTutorial()
{
    // 0x33f758: MenuManager::setTutorialIds(0x3074, 0x3075) (+0x48 / +0x4c) first, then push("Tutorial",
    // true), CHudManager::blink(6) and PlayerTest +0x17f = 1.
    unowned("showWeaponTutorial", "MenuManager::setTutorialIds 0x2e3e8d (MenuManager +0x48 / +0x4c)");
}

// +0x28 AnimObject over intro.bsprite.
std::int32_t RetailWorldScriptManagerHost::introAnimation() { return intro.animation; }
bool RetailWorldScriptManagerHost::introAnimationOver()
{
    return animationOver(intro, setupSprites.intro, "ScriptManager +0x28 intro");
}
void RetailWorldScriptManagerHost::updateIntroAnimation(std::int32_t) { intro.update(setupSprites.intro); }

// 0x33f680: if (+0x40 && +0x40->update(elapsed)) SafeDelete(+0x40): the +0x40 slot's owner (K31) runs it.
bool RetailWorldScriptManagerHost::updateRevive(std::int32_t elapsed) { return o.reviveSlot.updateRevive(elapsed); }
