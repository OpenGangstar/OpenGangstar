#include "retail_script_manager_draw.h"

#include "retail_mission_lifecycle.h"
#include "retail_script_vm.h"
#include "retail_session.h"
#include "retail_sprite_globals.h"
#include "world_host_mission.h"
#include "world_host_mission_flow.h"
#include "world_host_script_manager.h"
#include "world_session.h"

#include <stdexcept>
#include <string>
#include <utility>

// ---------------------------------------------------------------- ScriptManager::draw 0x33fe71
void retailScriptManagerDraw(RetailScriptManagerDrawHost &host)
{
    // 0x33fe7a ldrb +0x4c; bne 0x33fe86 (return).
    if (host.paused())
        return;
    // 0x33fe96 GetScreenDimensions(w, h): only the dead Rct<int> region reads them.
    (void)host.screenDimensions();
    // 0x33feb2 isInCinematic; true: drawCinematicBars 0x33d351 (the Rct temporaries have no effect).
    if (host.inCinematic())
        host.drawCinematicBars();
    // 0x33fef2 +0x28 ->+0x10 != -1 (adds #1; beq): AnimObject::Draw.
    if (host.introAnimation() != -1)
        host.drawIntroAnimation();
    // 0x33fefe +0x38 ->+0x10 != -1: +0x30 SetAnim(3, 1), +0x30 Draw, +0x38 Draw.
    if (host.characterAnimation() != -1) {
        host.setUnknown48Animation(3, 1);
        host.drawUnknown48Animation();
        host.drawCharacterAnimation();
    }
    // 0x33ff1c s_fadeIntensity != -999 (0xfffffc19): > 255 stores 255, < 0 stores 0, then drawFade.
    const std::int32_t fade = host.fadeIntensity();
    if (fade != -999) {
        if (fade > 255)
            host.setFadeIntensity(255);
        else if (fade < 0)
            host.setFadeIntensity(0);
        host.drawFade();
    }
    // 0x33ff36 +0x34 ->+0x10 != -1: AnimObject::Draw.
    if (host.vehicleNameAnimation() != -1)
        host.drawVehicleNameAnimation();
    // 0x33ff42 +0x3c: Mission::draw.
    if (host.hasMission())
        host.drawMission();
    // 0x33ff4c +0x48 vt+0x14; 0x33ff9a vt+0x3c.
    if (host.skipButtonVisible())
        host.drawSkipButton();
    // 0x33ff58 +0x40: Revive::draw2d.
    if (host.hasRevive())
        host.drawRevive();
}

// ---------------------------------------------------------------- getAvailableMissionScripts 0x33fc01
std::int32_t retailGetAvailableMissionScripts(const RetailScriptVm &vm, const RetailMission *mission,
                                              std::vector<std::uint32_t> &output)
{
    struct Scripts {
        const RetailScriptVm &vm;
        const RetailMission *mission;
        std::int32_t count() const { return static_cast<std::int32_t>(vm.scriptCount()); }
        bool running(std::int32_t i) const { return vm.state(std::uint32_t(i)) == RetailScriptVm::State::running; }
        const RetailScriptCommand *peekCommand(std::int32_t i) const { return vm.peekCommand(std::uint32_t(i), 0); }
        std::int32_t missionId(std::int32_t i) const { return vm.missionId(std::uint32_t(i)); }
        std::int32_t currentMissionId() const {
            if (!mission)
                throw std::logic_error("ScriptManager::getAvailableMissionScripts 0x33fc01: ScriptManager +0x3c "
                                       "Mission is NULL (the original reads its +4 currentMissionId, 0x33fc4e).");
            return mission->fields().currentMissionId;
        }
    } scripts{vm, mission};
    return retailAvailableMissionScriptLoop(scripts, output);
}

// ---------------------------------------------------------------- PaintFrame rasterisation
void retailPaintSpriteCommand(const RetailSprite &sprite, const Image &atlas, const RetailHudCommand &command,
                              const std::optional<std::int32_t> &orthoOrientation, Image &frame, const char *caller)
{
    if (command.op != RetailHudCommand::Op::paintFrame)
        throw std::logic_error(std::string(caller) + ": a draw other than ASprite::PaintFrame 0x34a0f1 (Map::draw "
                                                     "0x328c49 / Background::draw2d 0x327568 / setTransform) is not "
                                                     "rasterised.");
    if (command.tinted)
        throw std::logic_error("ASprite::PaintModule 0x349e15: draw2DImage with ASprite::s_global_color set is "
                               "not rasterised.");
    if (command.clip != std::array<std::int32_t, 4>{0, 0, -1, -1})
        throw std::logic_error("ASprite::PaintModule 0x349e15: an ASprite clip rectangle other than the "
                               "constructor's is not rasterised.");
    for (const auto &image :
         retailSpritePaintFrameImages(sprite, command.frame, command.x, command.y, command.flags, false))
        retailDriverDraw2DImage(atlas, image, command.transformed ? command.transform : RetailSpriteGlobals::identity,
                                orthoOrientation, frame);
}

// ---------------------------------------------------------------- RetailWorldScriptManagerDraw
RetailWorldScriptManagerDraw::RetailWorldScriptManagerDraw(Owners owners) : o(std::move(owners))
{
    // ScriptManager::setup 0x33ea88: each new ASprite(name) 0x349ac1 then MakeImage(0, 0) (the texture), in setup's
    // order (+0x1c, +0x20, +0x24). The sprites are the K29 host's (loadRetailScriptManagerSprites).
    const auto &sprites = o.session.scriptManagerHost().sprites();
    introAtlas = loadRetailSpriteAtlas(o.files, "./intro.bsprite", sprites.intro, true);
    cinematicsHudAtlas =
        loadRetailSpriteAtlas(o.files, retailScriptManagerHudSpritePath(o.windowWidth), sprites.cinematicsHud, true);
    cinematicsCharAtlas = loadRetailSpriteAtlas(o.files, "./cinematics_char.bsprite", sprites.cinematicsChar, true);
}

RetailWorldScriptManagerDraw::~RetailWorldScriptManagerDraw() = default;

void RetailWorldScriptManagerDraw::draw(Image &frame)
{
    struct Target {
        Image *&slot;
        ~Target() { slot = nullptr; }
    } scope{target};
    target = &frame;
    retailScriptManagerDraw(*this);
}

void RetailWorldScriptManagerDraw::paint(const RetailSprite &sprite, const Image &atlas,
                                         const RetailHudDrawList &commands, const char *caller)
{
    if (!target)
        throw std::logic_error(std::string(caller) + " outside RetailWorldScriptManagerDraw::draw.");
    for (const auto &command : commands)
        retailPaintSpriteCommand(sprite, atlas, command, o.orthoOrientation, *target, caller);
}

bool RetailWorldScriptManagerDraw::paused() { return o.session.host().scriptManagerInstance().isPaused(); }
std::array<std::int32_t, 2> RetailWorldScriptManagerDraw::screenDimensions() { return o.screenDimensions(); }
bool RetailWorldScriptManagerDraw::inCinematic() { return o.session.host().inCinematic(); }

void RetailWorldScriptManagerDraw::drawCinematicBars()
{
    auto &k29 = o.session.scriptManagerHost();
    RetailHudDrawList commands;
    k29.cinematicBars().draw(k29.sprites().cinematicsHud, commands);
    paint(k29.sprites().cinematicsHud, cinematicsHudAtlas, commands, "ScriptManager::drawCinematicBars 0x33d351");
}

std::int32_t RetailWorldScriptManagerDraw::introAnimation()
{
    return o.session.scriptManagerHost().introAnimationObject().animation;
}

void RetailWorldScriptManagerDraw::drawIntroAnimation()
{
    auto &k29 = o.session.scriptManagerHost();
    RetailHudDrawList commands;
    k29.introAnimationObject().draw(k29.sprites().intro, commands);
    paint(k29.sprites().intro, introAtlas, commands, "AnimObject::Draw 0x34950d (ScriptManager +0x28)");
}

std::int32_t RetailWorldScriptManagerDraw::characterAnimation()
{
    return o.session.scriptManagerHost().characterAnimation().animation;
}

void RetailWorldScriptManagerDraw::setUnknown48Animation(std::int32_t id, std::int32_t flags)
{
    // AnimObject::SetAnim(int, int) 0x349401: SetAnim(int) 0x3493d9, then +0x18 = flags.
    auto &animation = o.session.scriptManagerHost().unknown48Animation();
    animation.setAnim(id);
    animation.frameLimit = flags;
}

void RetailWorldScriptManagerDraw::drawUnknown48Animation()
{
    auto &k29 = o.session.scriptManagerHost();
    RetailHudDrawList commands;
    k29.unknown48Animation().draw(k29.sprites().cinematicsHud, commands);
    paint(k29.sprites().cinematicsHud, cinematicsHudAtlas, commands, "AnimObject::Draw 0x34950d (ScriptManager +0x30)");
}

void RetailWorldScriptManagerDraw::drawCharacterAnimation()
{
    auto &k29 = o.session.scriptManagerHost();
    RetailHudDrawList commands;
    k29.characterAnimation().draw(k29.sprites().cinematicsChar, commands);
    paint(k29.sprites().cinematicsChar, cinematicsCharAtlas, commands,
          "AnimObject::Draw 0x34950d (ScriptManager +0x38)");
}

std::int32_t RetailWorldScriptManagerDraw::fadeIntensity()
{
    // Before loadScript builds the Script VM, s_fadeIntensity holds its .data initial value -999 (0x4b5978).
    const auto *scripts = o.session.host().scripts();
    return scripts ? scripts->vm().manager().fadeIntensity : -999;
}

void RetailWorldScriptManagerDraw::setFadeIntensity(std::int32_t value)
{
    auto *scripts = o.session.host().scripts();
    if (!scripts)
        throw std::logic_error("ScriptManager::draw 0x33fe71: s_fadeIntensity store before ScriptManager::loadScript "
                               "built the Script VM (its value there is -999, which draw never stores over).");
    scripts->vm().setFadeIntensity(value);
}

void RetailWorldScriptManagerDraw::drawFade()
{
    throw std::logic_error("ScriptManager::drawFade 0x33d2f5: IVideoDriver vt+0xc8 draw2DRectangle(SColor(" +
                           std::to_string(fadeIntensity() & 0xff) +
                           ", 0, 0, 0), rect(0, 0, w, h), NULL) has no Vulkan renderer path.");
}

std::int32_t RetailWorldScriptManagerDraw::vehicleNameAnimation()
{
    return o.session.scriptManagerHost().vehicleNameAnimationObject().animation;
}

void RetailWorldScriptManagerDraw::drawVehicleNameAnimation()
{
    RetailHudDrawList commands;
    o.session.scriptManagerHost().vehicleNameAnimationObject().draw(o.hudSprite, commands);
    paint(o.hudSprite, o.hudAtlas, commands, "AnimObject::Draw 0x34950d (ScriptManager +0x34)");
}

bool RetailWorldScriptManagerDraw::hasMission() { return o.session.host().mission() != nullptr; }

void RetailWorldScriptManagerDraw::drawMission()
{
    auto &k30 = o.session.missionHost();
    k30.beginConditionDraw();
    o.session.host().mission()->draw(k30);
    for (const auto &draw : k30.takeDraws()) {
        if (draw.op == RetailMissionOverlayDraw::Op::rectangle)
            throw std::logic_error("Mission::draw 0x33620d: IVideoDriver vt+0xc8 draw2DRectangle(SColor(" +
                                   std::to_string(draw.alpha) + ", 0, 0, 0), rect(0, 0, " +
                                   std::to_string(draw.width) + ", " + std::to_string(draw.height) +
                                   "), NULL) has no Vulkan renderer path.");
        if (draw.commands.empty())
            continue;
        const auto *sprite = k30.introSprite();
        if (!sprite)
            throw std::logic_error("Mission::draw 0x33620d: an intro AnimObject::Draw with no Mission +0x78 "
                                   "introSprite.");
        auto atlas = missionIntroAtlases.find(k30.introSpriteName());
        if (atlas == missionIntroAtlases.end())
            atlas = missionIntroAtlases
                        .emplace(k30.introSpriteName(),
                                 loadRetailSpriteAtlas(o.files, k30.introSpriteName(), *sprite, true))
                        .first;
        paint(*sprite, atlas->second, draw.commands, "AnimObject::Draw 0x34950d (Mission +0x20 introAnimation)");
    }
}

bool RetailWorldScriptManagerDraw::skipButtonVisible()
{
    return o.session.scriptManagerHost().skipButton().isVisible();
}

void RetailWorldScriptManagerDraw::drawSkipButton()
{
    auto &k29 = o.session.scriptManagerHost();
    RetailHudDrawList commands;
    k29.skipButton().draw2d(commands); // VirtualButton vtable 0x4ac8b0 +0x3c: HudElement::draw2d 0x3288a1
    paint(k29.sprites().cinematicsHud, cinematicsHudAtlas, commands, "HudElement::draw2d 0x3288a1 (ScriptManager +0x48)");
}

bool RetailWorldScriptManagerDraw::hasRevive() { return o.session.missionManagerHost().revive() != nullptr; }

void RetailWorldScriptManagerDraw::drawRevive()
{
    // Revive::draw2d 0x338b8d: only state (+0) 3.
    if (o.session.missionManagerHost().revive()->state != 3)
        return;
    auto &revive = o.session.reviveHost();
    RetailHudDrawList commands;
    revive.animationObject(RetailReviveHost::cashLost).draw(o.hudSprite, commands);      // +4 Draw
    paint(o.hudSprite, o.hudAtlas, commands, "AnimObject::Draw 0x34950d (Revive +4)");
    commands.clear();
    revive.animationObject(RetailReviveHost::cashRemaining).draw(o.hudSprite, commands); // +8 Draw
    paint(o.hudSprite, o.hudAtlas, commands, "AnimObject::Draw 0x34950d (Revive +8)");
    // +0x18 vt+0x3c Cash::draw2d 0x327be9: nothing without a Player or while hidden.
    const auto &cash = revive.cashObject();
    if (o.session.player() && cash.isVisible())
        throw std::logic_error("Revive::draw2d 0x338b8d: Cash::draw2d 0x327be9 (setTransform(ETS_WORLD, identity) and "
                               "the StringManager::formatAmount digits) is not rasterised.");
}
