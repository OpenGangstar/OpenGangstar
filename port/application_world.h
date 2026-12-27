#pragma once

// The owners of the application that the world session borrows, and the session over them.
#include "application_input.h"
#include "filesystem.h"
#include "menu_runtime.h"
#include "menu_runtime_map.h"
#include "retail_application.h"
#include "retail_controls.h"
#include "retail_hud.h"
#include "retail_retro_effect.h"
#include "retail_script_manager_draw.h"
#include "retail_video_rect.h"
#include "win32_touch.h"
#include "world_session.h"

// ---------------------------------------------------------------- OG-284: the application's world session
// The run-time switch (STATE_MACHINE.md "OG-284"): `--retail-session` or OPENGANGSTAR_RETAIL_SESSION=1 replaces the
// MainMenu Continue / New Game CityRender start with a production RetailWorldSession on the application
// StateMachine. Off (the default) the old CityRender path runs unchanged until OG-288 / OG-289 / OG-290 retire it.
//
// ApplicationWorld holds the Application::Init 0x2d5591 owners that RetailApplication does not hold yet, in Init
// order, and the RetailWorldSession over them. They are not RetailApplication members while the switch exists:
// with it off, CityRender keeps its own RetailHud / RetailCameraManager (the OG-151 duplicates). OG-290 removes the
// switch and moves them into RetailApplication. OG-679: the SoundManager is the application's one already
// (presentImages). The rows whose original object is the world's are facades that resolve the session at the
// call (the session is built after them and borrows them); a row reached with no session, or before the world
// load step that creates its object, throws std::logic_error naming the original function.
// OG-398: Application +0x4c CHudManager (Application::Init 0x2d56a8) over "./huds.bsprite": built with the
// application (presentImages, bound with RetailApplication::bindHud) and borrowed by each ApplicationWorld.
struct ApplicationHud {
    explicit ApplicationHud(ResourceFileSystem& files);
    RetailSprite sprite;
    RetailHud hud;
    RetailRetroEffect retroEffect; // OG-695: +132's texture and material
};

class ApplicationWorld {
  public:
    ApplicationWorld(RetailApplication& application, ResourceFileSystem& files, Win32TouchInput& touch,
                     MenuRuntime& menu, ApplicationHud& applicationHud, RetailRandom48& random48,
                     RetailVirtualTimer& virtualTimer, bool gameContinue, RetailScenePoolTimer* deviceClock = nullptr);
    ~ApplicationWorld();
    // OG-385: Application::Quit 0x2d4cd0's popState loop (0x2d4d0a..0x2d4d1a) and the session's GS3DStuff::tearDown
    // 0x2d4d1c steps (~RetailWorldSession), with the bindings into the application's MenuRuntime / GS* menus ended
    // first. The application-level tearDown steps (MenuManager::tearDown, Map::clean, CarSounds::Clean,
    // SoundManager::clear) are the quit sequence's (presentImages). Runs once; the destructor runs it if the
    // sequence did not.
    void quit();
    // OG-476: the in-game menu's quit to the main menu, Menus::Map::Update 0x2ebb31's confirmed branch (Map::Notify
    // button 3 set +0x68, Menus::Confirm::Confirmed 0x2e7385 true), 0x2ebb96..0x2ebc36, over this world and the
    // application's MenuManager: the quit save, PlayerTest::switchContext(0, false), the MenuManager texts / anims /
    // popAll, the popState loop, SoundManager::endCutscene and GS3DStuff::unload (quit() releases the session, then
    // CHudManager::init). The caller then destroys this world (unload's SoundManager::clear) and runs
    // switchState<GSMainMenu>'s ctor (MenuRuntime::enterMainMenu). Runs once, on a loaded game.
    void quitToMainMenu();
    // OG-478: who runs Menus::Map::Update's confirmed quit (RetailMenuHost::quitToMainMenu) when the in-game menu
    // reaches it: the application loop, which runs quitToMainMenu() and switchState<GSMainMenu>'s ctor
    // (MenuRuntime::enterMainMenu) inside that MenuManager::update, as the original does (Map::Update 0x2ebc36), and
    // destroys this world once update() has returned.
    void bindQuitToMainMenu(std::function<void()> quit) { quitToMainMenuRequest = std::move(quit); }
    ApplicationWorld(const ApplicationWorld&) = delete;
    ApplicationWorld& operator=(const ApplicationWorld&) = delete;

    RetailWorldSession& session() { return *world; }
    RetailAudio& soundManager() { return audio; } // OG-664: SoundManager::getInstance 0x2d40cc
    // StateMachine::switchState<GSLoading> 0x2e7479 (Menus::MainMenu::Notify 0x2ea478's load start).
    void enterLoading() { world->enterLoading(); }
    // Application::_Update 0x2d4a00 (OG-288): the registered IUpdatables (CHudManager's components, EventManager,
    // CHudManager), stateMachine->update((double)ms) (vt+8, 0x2d4a38) through the session (which also binds its
    // step-2 owners), then MenuManager::update 0x2e4e7d. Returns true on the update whose top state changed
    // (Application::Update then skips _Draw).
    bool update(int32_t milliseconds);
    // OG-288 Application::_Draw 0x2d4fe1 after StateMachine::draw (the scene drawables, drawn by the caller): the
    // HUD drawables (CHudManager's components, regDrawableComponents 0x323be8), StateMachine::draw2d (vt+0x10),
    // ScriptManager::draw 0x33fe71 and MenuManager::draw 0x2e4695, into `frame` (OG-752: the frame's 2D
    // draws, over its scene). Unported layers throw std::logic_error naming the original function.
    void drawOverlays(SessionUiDraws& frame);
    // OG-407: the HUD draw list the last drawOverlays drew (CHudManager's draw2d calls, in issue order): the
    // retail-session smoke pins it (the frame's pixels over the GPU's 3D scene are not reproducible across devices).
    const RetailHudDrawList& lastHudDraw() const { return hudDrawn; }
    // OG-479: bIsInCutscene 0x4b67b0 as this world's session writes it (Application::appKeyPressed / appKeyReleased).
    bool inCutscene() const { return hudInCutscene; }
    // OG-677: Esc / gamepad B is the skip or the exit sight button's now, not the Android Back key's.
    bool playInputTakesBack() const { return playInput && playInput->takesBack(); }
    // OG-677 review: the Android keys wait while a caption is being closed.
    bool playInputClosesCaption() const { return playInput && playInput->closesCaption(); }
    const RetailCameraManager& cameraManager() const { return camera; }

  private:
    RetailWorldSession& require(const char* row);
    RetailMission& missionState(const char* row); // OG-478: ScriptManager::getMission 0x33d08d
    // OG-481: PlayerTest::GetPlayer 0x300dc9 and Application +0x50 WeaponManager of the session (the cheat rows; the
    // original dereferences both without a NULL test).
    RetailPlayerObject& menuPlayer(const char* row);
    RetailWeaponManager& menuWeapons(const char* row);
    // CHudManager's per-frame reads (HealthBar / ArmorBar / CarBar / Ammo / MiniMap / WantedMeter / Cash), from
    // the session's owners; the MiniMap scene lives in hudMinimap* until the next call.
    RetailHud::Frame hudFrame(double elapsedMs);
    // PaintFrame's draw2DImage calls over the HUD sprite's texture (ASprite::ASprite(retailHudSpritePath)), 1:1 on
    // the device screen (OG-508).
    void paintHud(const RetailHudDrawList& commands, SessionUiDraws& frame);
    RetailHudDrawList hudDrawn; // lastHudDraw

    // K15: every RetailExplosionHost row on the session's RetailWorldExplosion (explosionHost()).
    struct Explosion final : RetailExplosionHost {
        ApplicationWorld& w;
        explicit Explosion(ApplicationWorld& world) : w(world) {}
        RetailWorldExplosion& k15() { return w.require("RetailExplosionHost (K15)").explosionHost(); }
        std::vector<RetailEffectObject> queryOwners(float lx, float ly, float ux, float uy) override {
            return k15().queryOwners(lx, ly, ux, uy);
        }
        RetailEffectPoint objectPosition(RetailEffectObject o) override { return k15().objectPosition(o); }
        void objectApplyDamage(RetailEffectObject o, std::int32_t a, RetailEffectObject s, bool f) override {
            k15().objectApplyDamage(o, a, s, f);
        }
        std::int32_t objectCategory(RetailEffectObject o) override { return k15().objectCategory(o); }
        std::uint32_t objectFlags240(RetailEffectObject o) override { return k15().objectFlags240(o); }
        std::int32_t objectHealth(RetailEffectObject o) override { return k15().objectHealth(o); }
        std::uint32_t objectFlags4(RetailEffectObject o) override { return k15().objectFlags4(o); }
        void storeObjectFlags4(RetailEffectObject o, std::uint32_t v) override { k15().storeObjectFlags4(o, v); }
        void* objectSceneNode(RetailEffectObject o) override { return k15().objectSceneNode(o); }
        void* objectShadowNode(RetailEffectObject o) override { return k15().objectShadowNode(o); }
        bool objectIsPlayer(RetailEffectObject o) override { return k15().objectIsPlayer(o); }
        RetailEffectObject lockTarget() override { return k15().lockTarget(); }
        void lockClearTarget() override { k15().lockClearTarget(); }
        void setNodeVisible(void* n, bool v) override { k15().setNodeVisible(n, v); }
        void loadExplosion(RetailExplosionGlobals& g) override { k15().loadExplosion(g); }
        void setNodePosition(void* n, const RetailEffectPoint& p) override { k15().setNodePosition(n, p); }
        void updateNodeAbsolutePosition(void* n, bool r) override { k15().updateNodeAbsolutePosition(n, r); }
        void setMaterialFlag(void* n, std::uint32_t f, bool v) override { k15().setMaterialFlag(n, f, v); }
        bool restartExplosionTimeline(void* n) override { return k15().restartExplosionTimeline(n); }
    };
    // K04: GS3DStuff::SetMaterialFiltering 0x2dc4a9 on the session's RetailWorldPlayerContext, the one owner of
    // the ITexture filter fields (built by GS3DStuff::load step 9, PlayerTest(b2World*) 0x303701).
    struct TextureFiltering final : RetailVehicleSceneTextureFiltering {
        ApplicationWorld& w;
        explicit TextureFiltering(ApplicationWorld& world) : w(world) {}
        void setMaterialFiltering(RetailActorSceneNode& node, bool bilinear, bool trilinear) override;
    };
    // K12: Weapon::playReloadSound 0x330acd on the Weapon object of the RetailWeapon (the session's K17
    // RetailWorldNpcHost::weaponState: the canonical Weapon objects and the WeaponManager lists).
    struct ReloadSound final : RetailWeaponReloadSound {
        ApplicationWorld& w;
        explicit ReloadSound(ApplicationWorld& world) : w(world) {}
        void playReloadSound(RetailWeapon& weapon) override;
    };
    // K05: the Player's combat view, RetailWorldPlayerCombat over the session's K18 RetailWorldCharacterCombat,
    // Character statics, K05 RetailWorldPlayerFrame and K17 host (built at the first call after step 9).
    struct PlayerCombat final : RetailPlayerCombatSource {
        ApplicationWorld& w;
        std::unique_ptr<RetailWorldPlayerCombat> source;
        explicit PlayerCombat(ApplicationWorld& world) : w(world) {}
        RetailCharacterCombatContext playerCombat(RetailTargetEntity& player) override;
    };
    // K04: PlayerTest::Respawn 0x3049e5, RetailWorldPlayerRespawn over the session's K28 owners (a
    // RetailWorldSessionScriptGameOwners view bound to the session), K33 RetailWorldScriptObjects and K14
    // RetailWorldPlayerWeaponHost.
    struct PlayerRespawn final : RetailPlayerRespawn {
        ApplicationWorld& w;
        RetailWorldSessionScriptGameOwners owners;
        std::unique_ptr<RetailWorldPlayerRespawn> respawner;
        explicit PlayerRespawn(ApplicationWorld& world) : w(world) {}
        void respawn() override;
    };
    // CHudManager +0x24 AnalogStick(sprite, 0, 1), +0x28 Wheel(sprite, 115), +0x50 SlideControl(sprite, 100, 101, 1),
    // +0x54 SlideControl(sprite, 102, 103, 0) (OG-277) over the application TouchScreenBase and Application +0x38
    // EventManager, and CControlManager +8 CDrivingControlHandler: the EventManager and CControlManager are the
    // session host's, so the controls are built with the session (bind); a call before throws.
    struct HudControls final : RetailWorldHudControls {
        std::optional<RetailAnalogStick> stick;
        std::optional<RetailWheel> wheel;
        std::optional<RetailSlideControl> slide80, slide84;
        std::optional<RetailWorldHudControlBinding> binding;
        // OG-288: the four slots' HudElement and draw2d for RetailHud (RetailHud::bindControls).
        std::optional<RetailControlHudDrawables> drawables;
        void bind(const RetailSprite& sprite, TouchScreenBase& screen, RetailEventManager& events,
                  RetailDrivingControlHandler& driving);
        RetailWorldHudControlBinding& bound(const char* callee);
        void analogStickMode(std::int32_t mode) override { bound("AnalogStick::switchMode 0x326341").analogStickMode(mode); }
        void enableAccelerometer() override { bound("CDrivingHud::show 0x3230ad").enableAccelerometer(); }
        void disableAccelerometer() override {
            bound("CDrivingControlHandler::disableAccelerometer 0x32d945").disableAccelerometer();
        }
        RetailHudElement* controlElement(std::uint16_t slot) override {
            return bound("CHudManager::blink 0x323705").controlElement(slot);
        }
    };
    // OG-288: RetailApplicationGSMenus' world rows (GSInGameMenu / GSWeaponShopMenu / GSCarRepairMenu /
    // GSCarRentalMenu / GSFade callees) on this world's owners: PlayerTest the session's Player, the Vehicle the
    // session's (K10 npcVehicles), AchievementManager the session's state (OG-353: CHudManager / SoundManager /
    // CameraManager are bound with bindWorldOwners).
    struct GSMenuRows final : RetailApplicationWorldRows {
        ApplicationWorld& w;
        explicit GSMenuRows(ApplicationWorld& world) : w(world) {}
        RetailPlayerObject& player(const char* callee);
        void stopPlayer() override { player("PlayerTest::Stop 0x301a3d").stop(); }
        RetailVehicle* playerVehicle() override;
        std::int32_t playerAmbientSound() override {
            return player("PlayerTest::getAmbientSound 0x300e0d").getAmbientSound();
        }
        void subPlayerCash(std::int32_t amount) override;
        void stopVehicle(RetailVehicle& vehicle) override { vehicle.stop(); }
        void repairVehicle(RetailVehicle& vehicle) override { vehicle.repair(); }
        void updateCarSounds(RetailVehicle& vehicle) override {
            const auto state = vehicle.state();
            w.require("Vehicle::UpdateCarSounds 0x30822d").vehicleHost().updateCarSounds(vehicle, state.enginePitchSpeed,
                                                                                         state.gear);
        }
        void immobilizeVehicle(RetailVehicle& vehicle) override { vehicle.immobilize(); }
        void mobilizeVehicle(RetailVehicle& vehicle) override { vehicle.mobilize(); }
        void recordRepair(std::int32_t amount) override {
            w.require("AchievementManager::recordRepair 0x345ac5").achievementState().recordRepair(amount);
        }
    };

    RetailApplication& app;
    ResourceFileSystem& files;
    Win32TouchInput& touch;
    MenuRuntime& menu;
    // OG-367: the device's irr::os::Timer virtual timer (presentImages, started at device creation), lent to the session.
    RetailVirtualTimer& virtualTimer;
    // Application +0x24 IVideoDriver: CNullDriver +0x100 option word (CNullDriver ctor 0x12).
    RetailVideoDriverOptions driverOptions;
    // Application +0x58: Application::Init 0x2d56f0 stores 60 (GS3DStuff::load step 1 rewrites it).
    std::int32_t targetFrameRate = 60;
    // Application::Init's s_materialRenderer (0x2d5750). OG-288: its MaterialRenderer registry (createMaterialRenderers,
    // the GameSWF render handler id 27) is the one MenuRuntime's renderer built (MenuRuntime::materialRenderers).
    std::shared_ptr<RetailMaterialRenderer> applicationMaterialRenderer;
    // OG-679: SoundManager::getInstance 0x2d40cd: the application's one, which the main menu played on before.
    RetailAudio& audio;
    RetailCameraManager camera; // CameraManager::getInstance 0x332539
    // Menus::MainMenu +0x68 (GameContinue 0x2e738d): Notify 0x2ea478 stores 1 for Continue (button 0) only.
    RetailMainMenuState mainMenu;
    // Application +0x4c CHudManager over "./huds.bsprite" (Application::Init 0x2d56a8; OG-398: the application's
    // ApplicationHud, borrowed) and bIsInCutscene 0x4b67b0.
    const RetailSprite& hudSprite;
    // OG-288: ASprite::ASprite("./huds.bsprite")'s texture (the driver's getTexture over ./huds + .bmp / .png /
    // .tga / .psd), sampled by PaintModule's draw2DImage.
    Image hudAtlas;
    RetailHud& hud;
    RetailRetroEffect& retroEffect;
    bool hudInCutscene = false;
    HudControls hudControls;
    GSMenuRows gsMenuRows{*this};
    // hudFrame's MiniMap inputs (RetailHud::Frame::minimap points here).
    RetailMinimapFollowed hudMinimapFollowed;
    RetailMinimapScene hudMinimapScene;
    // OG-345: borrowed, the process's one irr::os::Randomizer and its one lrand48 stream (seeded once, at
    // Application::Init 0x2d56ea, by presentImages before this world exists).
    RetailIrrlichtRandomizer& randomizer = retailApplicationRandomizer();
    RetailRandom48& random;
    RetailFailureCutsceneStatics failureCutscenes; // GSFailure::s_bCutscene*
    // K21: AIManager::getInstance 0x2dbae9, built before the session (it outlives the session's EventManager); its
    // world rows resolve the session per call (RetailWorldSessionAiParts).
    RetailWorldSession* current = nullptr;
    RetailWorldSessionAiParts aiParts{[this]() { return current; }};
    RetailWorldAi ai;
    Explosion explosion{*this};
    TextureFiltering textureFiltering{*this};
    ReloadSound reloadSound{*this};
    PlayerCombat playerCombat{*this};
    PlayerRespawn playerRespawn{*this};
    std::unique_ptr<RetailWorldSession> world;
    // ScriptManager::getInstance 0x33d361: the session host's ScriptManager with its K29 / K31 hosts, bound into
    // the application (GS* menus) and the session (GSFailure / GSBustedMenu).
    std::unique_ptr<RetailWorldScriptManagerInstanceBinding> scriptManager;
    // OG-361: the IVideoDriver 2D state of Application::_Draw's overlays (beginScene2D .. endScene2D): the screen, the
    // world matrix the draws share and the driver's +0x4bc. The HUD drawables, the GS* states' draw2d and
    // ScriptManager::draw all draw through it.
    RetailVideoDriver2D driver2D{app.driver().orientation.ortho};
    // OG-354: ScriptManager::draw 0x33fe71 over the session (and the setup sprites' textures).
    std::unique_ptr<RetailWorldScriptManagerDraw> scriptManagerDraw;
    // OG-478: the Menus::Map callees outside the menu (MenuRuntime::bindInGame): Mission::getState /
    // getLastObjectiveText of the session, MenuManager's pause map over the application HUD's Map / TargetMarker /
    // MiniMap, and the quit of Map::Update (quitToMainMenuRequest).
    std::optional<RetailMenuInGameMap> menuMap;
    std::optional<RetailMenuInGameBinding> menuInGame;
    std::function<void()> quitToMainMenuRequest;
    std::optional<ApplicationPlayInput> playInput; // OG-677: the keyboard, the gamepad and the camera's touches
    // OG-478 review: true while update() runs. The quit owner (bindQuitToMainMenu) runs inside that update, so this
    // world must outlive it (presentImages' retiredWorld); the destructor stops the process if it does not.
    bool updating = false;
};
