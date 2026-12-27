#pragma once

// OG-354: ScriptManager::draw 0x33fe71 (336 B), ScriptManager::getAvailableMissionScripts 0x33fc01 (176 B) and
// the native ownership of ScriptManager::tearDown 0x33fda9 (200 B). Evidence: llvm-objdump --mcpu=arm1136jf-s of
// libsanangeles.so (SHA256 b322b642...); the Unicorn oracle port/build/reviews/OG-354/og354_oracle.py replays the
// original draw / getAvailableMissionScripts bodies (tests/retail_script_manager_draw_original.inc).
//
// ScriptManager::draw 0x33fe71, in the original's order:
//   ldrb +0x4c (paused) != 0: return at once (0x33fe82).
//   Application::GetScreenDimensions 0x2d483d; isInCinematic 0x33d04d: true runs drawCinematicBars 0x33d351
//     (+0x2c AnimObject::Draw 0x34950d) and builds Rct<int>(110, h - 75, w, h), false Rct<int>(0, 0, w, 50). The
//     Rct temporaries only meet Rct<int>::_validate 0x335cc5 and are never read again (no observable effect).
//   +0x28 intro AnimObject: animation (+0x10) != -1 -> AnimObject::Draw.
//   +0x38 cinematic character AnimObject: animation != -1 -> +0x30 SetAnim(3, 1) 0x349401, +0x30 Draw, +0x38 Draw.
//   s_fadeIntensity != -999: clamp to 0..255 (the store is the static's: 0x33ff96 / 0x33ffa6), then drawFade 0x33d2f5
//     (IVideoDriver vt+0xc8 draw2DRectangle(SColor(s_fadeIntensity low byte, 0, 0, 0), rect(0, 0, w, h), NULL)).
//   +0x34 vehicle-name AnimObject: animation != -1 -> AnimObject::Draw.
//   +0x3c Mission non-NULL -> Mission::draw 0x33620d.
//   +0x48 skip VirtualButton: vt+0x14 isVisible -> vt+0x3c draw2d (HudElement::draw2d 0x3288a1).
//   +0x40 Revive non-NULL -> Revive::draw2d 0x338b8d (state +0 == 3: +4 Draw, +8 Draw, +0x18 Cash vt+0x3c draw2d).
// The animation tests are `!= -1` (adds #1; beq): another negative animation still calls AnimObject::Draw, which then
// draws nothing.
//
// ScriptManager::tearDown 0x33fda9 (GS3DStuff::tearDown 0x2df426's ScriptManager step) deletes, in order: the +0x48
// skip VirtualButton (vt+4), SafeDelete<AnimObject> of +0x34, +0x2c, +0x30, +0x28, the ASprites +0x20, +0x24, +0x1c
// (vt+4), SafeDelete<AnimObject> +0x38, the Race +0x44 and Mission +0x3c (vt+4), then SafeDelete<Script> of every
// script and delete[] of the +0 table (+0 = NULL). Nothing but frees: no callee outside the destructors. Natively each
// is owned by value: the skip button, AnimObjects and sprites by the K29 RetailWorldScriptManagerHost
// (world_host_script_manager.h, ScriptManager::setup's objects), the Race / Mission / Script table by the session's
// RetailSessionHost (raceObject / missionObject / scriptExecution). application_world.cpp ApplicationWorld's teardown
// (~ApplicationWorld after Application::Quit's popState loop) destroys them with their owners; there is no separate
// tearDown entry. The Mission D0 0x335f91 (its conditions' D0s) is the RetailSessionHost missionObject destructor.
// OG-486: on the quit to the main menu (GS3DStuff::unload) RetailSessionHost::unloadScriptManager deletes the Race,
// the Mission (Mission::clearConditions first) and the scripts before GameObjectManager::Clear, as ScriptManager::unload
// 0x33fcb0 does; this tearDown order is Application::Quit's.
// The order differs (the session's Mission / scripts go before the K29 objects); no destructor of either reads the
// other.

#include "retail_gs_failure.h"
#include "retail_hud.h"
#include "retail_sprite.h"
#include "retail_video_rect.h"
#include "texture.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class FileSystemBase;
class RetailMission;
class RetailScriptVm;
class RetailWorldSession;

// ScriptManager::draw 0x33fe71's callees, in call order. Each row is one original read or call; there are no defaults.
class RetailScriptManagerDrawHost {
  public:
    virtual ~RetailScriptManagerDrawHost() = default;
    virtual bool paused() = 0;                                  // ldrb +0x4c
    virtual std::array<std::int32_t, 2> screenDimensions() = 0; // Application::GetScreenDimensions 0x2d483d
    virtual bool inCinematic() = 0;                             // ScriptManager::isInCinematic 0x33d04d
    virtual void drawCinematicBars() = 0;                       // drawCinematicBars 0x33d351: +0x2c AnimObject::Draw
    virtual std::int32_t introAnimation() = 0;                  // +0x28 ->+0x10
    virtual void drawIntroAnimation() = 0;                      // +0x28 AnimObject::Draw 0x34950d
    virtual std::int32_t characterAnimation() = 0;              // +0x38 ->+0x10
    virtual void setUnknown48Animation(std::int32_t id, std::int32_t flags) = 0; // +0x30 SetAnim(int, int) 0x349401
    virtual void drawUnknown48Animation() = 0;                  // +0x30 AnimObject::Draw
    virtual void drawCharacterAnimation() = 0;                  // +0x38 AnimObject::Draw
    virtual std::int32_t fadeIntensity() = 0;                   // ScriptManager::s_fadeIntensity
    virtual void setFadeIntensity(std::int32_t value) = 0;      // its clamp stores (0x33ff96 / 0x33ffa6)
    virtual void drawFade() = 0;                                // ScriptManager::drawFade 0x33d2f5
    virtual std::int32_t vehicleNameAnimation() = 0;            // +0x34 ->+0x10
    virtual void drawVehicleNameAnimation() = 0;                // +0x34 AnimObject::Draw
    virtual bool hasMission() = 0;                              // +0x3c != NULL
    virtual void drawMission() = 0;                             // Mission::draw 0x33620d
    virtual bool skipButtonVisible() = 0;                       // +0x48 vt+0x14 (HudElement::isVisible)
    virtual void drawSkipButton() = 0;                          // +0x48 vt+0x3c (HudElement::draw2d 0x3288a1)
    virtual bool hasRevive() = 0;                               // +0x40 != NULL
    virtual void drawRevive() = 0;                              // Revive::draw2d 0x338b8d
};

// ScriptManager::draw 0x33fe71 over `host`.
void retailScriptManagerDraw(RetailScriptManagerDrawHost &host);

// ScriptManager::getAvailableMissionScripts(std::vector<Script*>&) const 0x33fc01 over the Script VM's table: for each
// script (count re-read each iteration) whose getState 0x3390e1 is State2 (running): peekCommand(0) 0x3390e5, then
// getMissionId 0x3390c9; it is appended (push_back) when the mission id is not -1, not Mission +4
// (currentMissionId, read through ScriptManager +0x3c only on that path: a NULL Mission throws, the original
// dereferences it), the command is non-NULL and its opcode is 64. Returns the vector's size (with what it held
// before). `output` holds Script table indices (the Script* identities). The original's callers are
// Menus::ServiceMissions::GotFocus 0x2e8fe9 (0x2e9032) and ::Notify 0x2eb9dd (0x2eba4e), not ported yet.
//
// The loop over any script table: `Scripts` provides std::int32_t count() (ScriptManager +8), bool running(i)
// (getState == State2), const RetailScriptCommand* peekCommand(i) (peekCommand(0)), std::int32_t missionId(i) and
// std::int32_t currentMissionId() (ScriptManager +0x3c ->+4; NULL throws), each one original call or read.
template <class Scripts> std::int32_t retailAvailableMissionScriptLoop(Scripts &scripts,
                                                                       std::vector<std::uint32_t> &output)
{
    for (std::int32_t i = 0; i < scripts.count(); ++i) { // 0x33fc1e: +8 re-read every iteration
        if (!scripts.running(i))                          // 0x33fc2c getState == 2
            continue;
        const auto *command = scripts.peekCommand(i);     // 0x33fc3a
        const std::int32_t missionId = scripts.missionId(i); // 0x33fc44
        if (missionId == -1 || missionId == scripts.currentMissionId()) // 0x33fc48 / 0x33fc4c
            continue;
        if (!command || command->opcode != 64)            // 0x33fc54 / 0x33fc58
            continue;
        output.push_back(static_cast<std::uint32_t>(i));  // 0x33fc5e push_back
    }
    return static_cast<std::int32_t>(output.size());      // 0x33fc7e (end - begin) >> 2
}
// The loop over the Script VM's table and the session's Mission.
std::int32_t retailGetAvailableMissionScripts(const RetailScriptVm &vm, const RetailMission *mission,
                                              std::vector<std::uint32_t> &output);

// The production RetailScriptManagerDrawHost over the world session (application_world.cpp ApplicationWorld::drawOverlays):
//   paused               RetailSessionHost::scriptManagerInstance (RetailScriptManager::isPaused, +0x4c)
//   screenDimensions     the application screen (Application::GetScreenDimensions)
//   inCinematic          RetailSessionHost::inCinematic (+0x10)
//   +0x28 / +0x2c / +0x30 / +0x34 / +0x38 AnimObjects and +0x48 skip button: the K29 RetailWorldScriptManagerHost's
//                        setup objects over its sprites (+0x1c intro, +0x20 cinematics_hud, +0x24 cinematics_char) and,
//                        for +0x34, CHudManager +0x20 (huds.bsprite); their textures are this object's, loaded by the
//                        constructor (ScriptManager::setup's ASprite MakeImage) through loadRetailSpriteAtlas
//   s_fadeIntensity      the Script VM's ManagerState (RetailScriptVm::setFadeIntensity). Before loadScript builds the
//                        VM it is the static's initial .data value -999 (0x4b5978 = 0xfffffc19; unload 0x33fcb0 stores
//                        -999 again), so draw skips the fade there
//   drawFade             OG-361: draw2DRectangle(SColor(s_fadeIntensity low byte, 0, 0, 0), rect(0, 0, w, h), NULL)
//                        on the driver (RetailVideoDriver2D, retail_video_rect.h)
//   Mission::draw        RetailMission::draw over the K30 RetailWorldMissionHost (beginConditionDraw first: every
//                        IMissionCondition::draw is empty, 0x336a8d etc.); its rectangles go to draw2DRectangle(
//                        SColor(alpha, 0, 0, 0), rect(0, 0, w, h), NULL), its intro frames paint over Mission +0x78
//                        introSprite's texture (loaded on first use per name)
//   Revive::draw2d       the K31 RetailWorldMissionManagerHost +0x40 slot: state 3 paints the K31 RetailWorldReviveHost
//                        +4 / +8 AnimObjects over huds.bsprite, then its +0x18 Cash::draw2d 0x327be9 (RetailHudCash::
//                        draw2d: setTransform(ETS_WORLD, identity) and the StringManager::formatAmount digits through
//                        CHudManager's bound RetailHudInput)
// Every draw goes at once through the driver's 2D state (Owners::driver2D), which draw() requires inside
// Application::_Draw's beginScene2D / endScene2D.
class RetailWorldScriptManagerDraw final : private RetailScriptManagerDrawHost {
  public:
    struct Owners {
        RetailWorldSession &session;
        FileSystemBase &files;                // CResFileManager (the ASprite textures)
        std::int32_t windowWidth;             // sWindowWidth (ScriptManager::setup's cinematics_hud choice)
        const RetailSprite &hudSprite;        // CHudManager +0x20
        const Image &hudAtlas;                // its texture
        std::function<std::array<std::int32_t, 2>()> screenDimensions;
        RetailVideoDriver2D &driver2D;        // OG-361: the IVideoDriver 2D state (screen, world matrix, +0x4bc)
        RetailHud &hud;                       // CHudManager (Cash::draw2d's bound RetailHudInput)
    };
    explicit RetailWorldScriptManagerDraw(Owners owners);
    ~RetailWorldScriptManagerDraw() override;
    RetailWorldScriptManagerDraw(const RetailWorldScriptManagerDraw &) = delete;
    RetailWorldScriptManagerDraw &operator=(const RetailWorldScriptManagerDraw &) = delete;

    // ScriptManager::draw 0x33fe71 on Owners::driver2D (inside its beginScene2D / endScene2D).
    void draw();
    // OG-741: the draws GSFailure::draw2d 0x2e1e15 made (RetailWorldSession::takeFailureDraws), on the same driver: its
    // draw2DRectangle, then its +4 AnimObject over getCinematicsHudSprite 0x33d0a5 (the sprite and texture of the
    // cinematic bars). StateMachine::draw2d 0x2d64cd runs before ScriptManager::draw, so this does too.
    void drawFailure(const std::vector<RetailGSFailureDraw> &draws);

  private:
    bool paused() override;
    std::array<std::int32_t, 2> screenDimensions() override;
    bool inCinematic() override;
    void drawCinematicBars() override;
    std::int32_t introAnimation() override;
    void drawIntroAnimation() override;
    std::int32_t characterAnimation() override;
    void setUnknown48Animation(std::int32_t id, std::int32_t flags) override;
    void drawUnknown48Animation() override;
    void drawCharacterAnimation() override;
    std::int32_t fadeIntensity() override;
    void setFadeIntensity(std::int32_t value) override;
    void drawFade() override;
    std::int32_t vehicleNameAnimation() override;
    void drawVehicleNameAnimation() override;
    bool hasMission() override;
    void drawMission() override;
    bool skipButtonVisible() override;
    void drawSkipButton() override;
    bool hasRevive() override;
    void drawRevive() override;

    void paint(const RetailSprite &sprite, const Image &atlas, const RetailHudDrawList &commands, const char *caller);
    Owners o;
    Image introAtlas, cinematicsHudAtlas, cinematicsCharAtlas; // +0x1c / +0x20 / +0x24 textures
    std::map<std::string, Image> missionIntroAtlases;          // Mission +0x78 textures by sprite name
};
