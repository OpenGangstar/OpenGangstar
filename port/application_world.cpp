#include "application_world.h"

#include "retail_radio.h"
#include "session_ui_draws.h"

namespace {
// OG-508: CHudManager::CHudManager 0x324d0a..0x324d12 / 0x3253e0's sprite by sWindowWidth (retailHudSpritePath:
// ./huds.bsprite above 800, else ./huds_2.bsprite). OPENGANGSTAR_OG508_LEGACY_480 keeps ./huds.bsprite (OG-398).
const char* applicationHudSpritePath()
{
    const auto& screen = retailProcessDeviceScreen();
    return screen.legacy480 ? "./huds.bsprite" : retailHudSpritePath(screen.windowWidth);
}

RetailSprite readApplicationHudSprite(ResourceFileSystem& files)
{
    const std::unique_ptr<IFileStream> file(files.openResource(applicationHudSpritePath()));
    if (!file)
        throw std::runtime_error(std::string("Application::Init 0x2d56a8: CHudManager's ") + applicationHudSpritePath() +
                                 " is missing.");
    return readRetailSprite(*file);
}
}

ApplicationHud::ApplicationHud(ResourceFileSystem& files)
    : sprite(readApplicationHudSprite(files)), hud(sprite), retroEffect(files) {}

ApplicationWorld::ApplicationWorld(RetailApplication& application, ResourceFileSystem& assets, Win32TouchInput& screen,
                                   MenuRuntime& runtime, ApplicationHud& applicationHud, RetailRandom48& random48,
                                   RetailVirtualTimer& deviceTimer, bool gameContinue, RetailScenePoolTimer* deviceClock)
    : app(application), files(assets), touch(screen), menu(runtime), virtualTimer(deviceTimer),
      applicationMaterialRenderer(retailCreateApplicationMaterialRenderer()), audio(runtime.soundManager()),
      hudSprite(applicationHud.sprite), hudAtlas(loadRetailSpriteAtlas(assets, applicationHudSpritePath(), hudSprite, true)),
      hud(applicationHud.hud), retroEffect(applicationHud.retroEffect), random(random48),
      ai(RetailWorldAiOwners{[this]() -> RetailEventManager& { return require("AIManager EventManager").host().events(); },
                             [this]() { return require("PlayerTest::GetPlayer 0x300dc9").player().get(); },
                             [this]() -> RetailWantedLevelManager& {
                                 return require("WantedLevelManager::getInstance 0x2dba05").host().wantedInstance();
                             },
                             [this]() {
                                 require("WantedLevelManager::_processWantedLevel 0x342e05").host().processWantedLevel();
                             },
                             [this]() { return require("ScriptManager::isInCinematic 0x33d04d").host().inCinematic(); },
                             [this]() { return require("GameObjectManager::s_gom").loader().manager(); },
                             [this]() -> RetailLevelObjectTables& { return require("LevelObject::s_type").tables(); },
                             [this]() { return require("PhysicAttributes::s_heightmap").terrain(); },
                             [this]() -> RetailScenePoolTimer& { return require("IrrlichtDevice timer").timer(); },
                             random, aiParts.dependencies()})
{
    // Application::Init: createMaterialRenderers and the GameSWF render handler (OG-168: id 27) ran once, in
    // MenuRuntime's renderer (OG-288: one registry; GS3DStuff::load stage 0 adds the session's renderers to it).
    if (!menu.gameSwfMaterialRenderer())
        throw std::logic_error("Application::Init: the GameSWF material renderer (id 27) was not built.");
    // OG-664: SoundManager::SoundManager 0x353525 builds its RadioStationController member (0x35358a: constructor
    // 0x352335 reads ./RadioStation.gmap and ./RadioAds.array; no Randomizer draw). Without it the first station pick
    // after entering a car ended the game. A missing or malformed file throws here, naming it, as the session's other
    // required files do (AUDIO.md "OG-664").
    audio.attachRadio(loadRetailRadio(files), randomizer);
    // Menus::MainMenu::Notify 0x2ea478: +0x68 = 1 only for Continue (button 0); New Game leaves the ctor's 0.
    mainMenu.gameContinue = gameContinue;
    const auto screenSize = app.screenDimensions();
    // OG-508: sWindowWidth (the surface width: ScriptManager::setup's cinematics_hud choice), not the device width
    // GetScreenDimensions returns; the step-4 compile stream and (OG-515) the runtime drawAll's sort gate read it, so at
    // the default 854 the session's drawAll sorts its lists, actor entries included (their SMaterial word images,
    // RetailWorldSessionBoundary::actorMaterialWords). OPENGANGSTAR_OG515_UNSORTED_480=1 (diagnostic only) gives the
    // gate alone 480, OG-508's former port deviation.
    const std::int32_t windowWidth = retailProcessDeviceScreen().windowWidth;
    const std::optional<std::int32_t> diagnosticDrawAllWindowWidth =
        retailOg515Unsorted480() ? std::optional<std::int32_t>(480) : std::nullopt;
    world = std::make_unique<RetailWorldSession>(RetailWorldSessionOwners{
        files, windowWidth, driverOptions, targetFrameRate, audio, camera, mainMenu, menu.materialRenderers(),
        applicationMaterialRenderer, menu.menuManager(), touch, hud, hudInCutscene, hudControls, randomizer, random,
        failureCutscenes, reloadSound, explosion, ai, textureFiltering, playerCombat, playerRespawn, app.driver(),
        app.orientation(),
        RetailWorldSessionMissionOwners{hudSprite, [this] { return app.screenDimensions(); },
                                        [this](bool visible) { menu.setDialogArrow(visible); }},
        app.stateMachine(), app.loadingScreen(), deviceClock, app.drawAllWord(), &virtualTimer,
        &app.scriptManagerTutorials(), &app.strings(), &menu.achievementManager(), diagnosticDrawAllWindowWidth});
    current = world.get();
    playerRespawn.owners.bind(*world);
    hudControls.bind(hudSprite, touch, world->host().events(), world->host().controlManager().driving());
    // OG-319 table B: the session's K27 pushState<GS*Menu> go through the application's GS* menu callees.
    world->applicationStates().bindMenus(app.gsMenus());
    // ScriptManager::getInstance 0x33d361: the session host's ScriptManager with its K29 / K31 hosts.
    scriptManager = std::make_unique<RetailWorldScriptManagerInstanceBinding>(
        world->host().scriptManagerInstance(), world->scriptManagerHost(), world->missionManagerHost());
    world->bindScriptManager(scriptManager.get());
    app.bindScriptManager(scriptManager.get());
    scriptManagerDraw = std::make_unique<RetailWorldScriptManagerDraw>(RetailWorldScriptManagerDraw::Owners{
        *world, files, windowWidth, hudSprite, hudAtlas, [this] { return app.screenDimensions(); }, driver2D, hud});
    // MenuManager::update 0x2e4e7d's owners: the application TouchScreenBase and StateMachine::getTimeStamp 0x2d6195.
    menu.bindManagerOwners(touch, app.stateMachine());
    // OG-288: CHudManager's four control slots draw and route through their own HudElement (bound before any IHud
    // show), GSLoading::s_bGameLoaded is the session
    // loader's word, and the application's GS* menu rows reach this world's owners.
    hud.bindControls(&*hudControls.drawables);
    menu.bindGameLoaded(world->loader().gameLoadedWord());
    app.gsMenus().bindWorldRows(&gsMenuRows);
    app.gsMenus().bindWorldOwners(&world->hud(), &audio, &camera); // OG-353
    app.gsMenus().bindVideoDriver2D(&driver2D);                    // OG-361: the GS* states' draw2DRectangle
    // OG-478: GSInGameMenu's "Map" state (Menus::Map::GotFocus 0x2e90cd / Update 0x2ebb31 / LostFocus 0x2e92f5 and
    // Notify 0x2e78ad's Mission::getState) reaches this world's owners.
    menuMap.emplace(RetailMenuInGameMapOwners{
        RetailMenuMapOwners{[this] { return app.screenDimensions(); },
                            [this]() -> RetailPlayerObject* {
                                return require("PlayerTest::GetPlayer 0x300dc9 (MenuManager's pause map)").player().get();
                            },
                            touch, hud.minimap(), hudSprite},
        hud.map(), hud.targetMarker(), menu.menuManager().map});
    menuInGame.emplace(
        RetailMenuInGameOwners{
            [this] { return missionState("Menus::Map::Notify 0x2e78ad Mission::getState 0x335c99").getState(); },
            [this] {
                return missionState("Menus::Map::GotFocus 0x2e915a Mission::getLastObjectiveText 0x335c35")
                    .getLastObjectiveText();
            },
            [this] {
                if (!quitToMainMenuRequest)
                    throw std::logic_error("Menus::Map::Update 0x2ebb96: the quit to the main menu has no application "
                                           "owner (ApplicationWorld::bindQuitToMainMenu).");
                quitToMainMenuRequest();
            },
            // OG-479: Menus::ServiceMissions' ScriptManager::getAvailableMissionScripts 0x33fc01 and Mission::mission
            // (Script::getMissionId 0x3390c9) 0x335c19, and Menus::InfoAchievements' AchievementManager (the K13 one).
            [this] {
                const char* row = "Menus::ServiceMissions::GotFocus 0x2e9032 ScriptManager::getAvailableMissionScripts";
                const auto* scripts = require(row).host().scripts();
                if (!scripts) throw std::logic_error(std::string(row) + ": ScriptManager has no loaded scripts.");
                std::vector<uint32_t> out;
                (void)retailGetAvailableMissionScripts(scripts->vm(), &missionState(row), out);
                return out;
            },
            [this](uint32_t script) -> std::optional<RetailMenuMissionRecord> {
                const char* row = "Menus::ServiceMissions::Notify 0x2eba4e Mission::mission 0x335c19";
                const auto* scripts = require(row).host().scripts();
                if (!scripts) throw std::logic_error(std::string(row) + ": ScriptManager has no loaded scripts.");
                if (script >= scripts->vm().scriptCount())
                    throw std::out_of_range(std::string(row) + ": script " + std::to_string(script) +
                                            " is outside the ScriptManager table.");
                const auto* def = missionState(row).mission(scripts->vm().missionId(script));
                if (!def) return std::nullopt;
                return RetailMenuMissionRecord{def->cashReward, def->contact, def->field16,
                                               def->field20,    def->field28, def->field32};
            },
            [this]() -> const RetailAchievementState& {
                return require("Menus::InfoAchievements AchievementManager").achievementState();
            },
            // OG-481: Widgets::Mission::OnEvent 0x2ed215's start (the session's Script VM, K33 facade and Player, and
            // the application's GSInGameMenu::s_skipFadeIn) and ScriptManager::finishReviveAnims 0x33d0f1 (K31).
            [this](uint32_t script) {
                retailWorldMenuStartMissionScript(require("Widgets::Mission::OnEvent 0x2ed215"), script,
                                                  app.menuStatics().skipFadeIn);
            },
            [this] { require("ScriptManager::finishReviveAnims 0x33d0f1").missionManagerHost().finishReviveAnims(); },
            // OG-481: Menus::ServiceCorruption's WantedLevelManager (the K33 facade's rows) and PlayerTest cash (K31),
            // and the Menus::OptionGameSettings cheats over the session's Player, WeaponManager and Script VM.
            RetailMenuInGameOwners::World{
                [this] { return require("WantedLevelManager +8").scriptHost().wantedLevel(); },
                [this](int32_t level) { require("WantedLevelManager +8 store").scriptHost().setWantedLevel(level); },
                [this] {
                    require("WantedLevelManager::_processWantedLevel 0x342e05").scriptHost().processWantedLevel();
                },
                [this] { return require("PlayerTest +0x1a4").reviveHost().playerCash(); },
                [this](int32_t amount) { require("PlayerTest::subCash 0x30189d").reviveHost().subCash(amount); },
                [this] { return menuPlayer("PlayerTest +0x17e (damageDisabled)").damageDisabled; },
                [this](bool value) { menuPlayer("PlayerTest +0x17e (damageDisabled) store").damageDisabled = value; },
                [this] { return menuWeapons("WeaponManager::areAmmoUnlimited 0x331131").areAmmoUnlimited(); },
                [this](bool value) { menuWeapons("WeaponManager::unlimitedAmmo 0x331129").unlimitedAmmo(value); },
                [this] { return require("PlayerTest::isRichAsCroesus 0x300de5").reviveHost().richAsCroesus(); },
                [this](bool value) {
                    retailPlayerRichAsCroesus(menuPlayer("PlayerTest::richAsCroesus 0x300ddd").weaponState(), value);
                },
                [this] { menuWeapons("WeaponManager::unlockAllWeapons 0x331451").unlockAllWeapons(); },
                [this] { menuWeapons("WeaponManager::lockAllWeapons 0x3319a1").lockAllWeapons(); },
                [this](int32_t command) {
                    retailWorldMenuReachRunningCommand(require("ScriptManager::reachRunningCommand 0x33d271"), command);
                },
                [this] { retailWorldMenuRewindRunningScripts(require("ScriptManager::rewindRunningScripts 0x33ec05")); },
                [this](bool skip, int32_t script) {
                    retailWorldMenuResetGame(require("ScriptManager::resetGame 0x33ed95"), skip, script);
                },
                // OG-483: the Menus::ServiceWeaponShop / ServiceCarRental callees over the session's WeaponManager,
                // CHudManager (K11), Player and rented Vehicle chain (retailWorldMenuRentVehicle), and the
                // application StateMachine's popState for Menus::InGameWeaponShop / InGameCarRental::Hide.
                [this] { return menuWeapons("WeaponManager::getWeaponLimitedTo 0x3311d1").getWeaponLimitedTo(-1); },
                [this] { return require("PlayerTest +0x1ac").playerContext(); },
                [this] {
                    auto& player = menuPlayer("PlayerTest +0x1fc[+0x1ac]");
                    return player.contextArmor.at(static_cast<size_t>(player.context()));
                },
                [this](int32_t value) {
                    auto& player = menuPlayer("PlayerTest +0x1fc[+0x1ac] store");
                    player.contextArmor.at(static_cast<size_t>(player.context())) = value;
                },
                [this] { return menuPlayer("Character::getHealth 0x2f1475").getHealth(); },
                [this] { return menuPlayer("Character::getMaxHealth 0x2f146d").getMaxHealth(); },
                [this](int32_t value) { menuPlayer("PlayerTest +0xe0 (health) store").setHealth(value); },
                [this](int32_t index) {
                    const int32_t weapon = menuWeapons("WeaponManager::unlockWeapon 0x331665").unlockWeapon(index);
                    require("CHudManager::switchWeapon 0x323d19").hud().switchWeapon(weapon);
                },
                [this](int32_t metatype) {
                    retailWorldMenuRentVehicle(require("Menus::ServiceCarRental::Update 0x2eb12d"), metatype);
                },
                [this] { app.stateMachine().popState(); }}},
        *menuMap);
    menu.bindInGame(&*menuInGame);
    playInput.emplace(ApplicationPlayInput::Owners{*world, touch, hud, camera, menu, app.stateMachine(), [this] {
                                                       const auto size = app.screenDimensions();
                                                       return std::array<int32_t, 2>{size[0], size[1]};
                                                   }});
}

// ScriptManager::getInstance 0x33d361 ->getMission 0x33d08d: ScriptManager +0x3c, NULL before GS3DStuff::load step 11's
// loadMissions.
RetailMission& ApplicationWorld::missionState(const char* row)
{
    auto* mission = require(row).host().mission();
    if (!mission)
        throw std::logic_error(std::string(row) + ": ScriptManager +0x3c (the Mission) is NULL before GS3DStuff::load "
                                                  "step 11's loadMissions.");
    return *mission;
}

// OG-385: the application's quit sequence (presentImages, after the Win32 message loop) calls quit() before
// MenuManager::tearDown; a world destroyed any other way (an exception out of presentImages) runs it here.
ApplicationWorld::~ApplicationWorld()
{
    // OG-478 review: a world released inside its own update() (Menus::Map::Update's quit reaches the application
    // loop's quitToMainMenu there) would return through freed members: refuse it loudly in every build.
    if (updating)
        retailTeardownAbort("ApplicationWorld::~ApplicationWorld", "destroyed inside its own update() (the quit to the main "
                                                                   "menu must retire the world until update() has returned).");
    quit();
}

void ApplicationWorld::quit()
{
    if (!world) return; // already run by the quit sequence
    playInput.reset();
    // Application::Quit 0x2d4cd0: the session pops its states (they borrow its parts) before its owners die. The
    // application keeps its ScriptManager binding while they pop: the GS* menu dtors (retail_gs_menus.h) reach
    // ScriptManager::resume 0x33cffd through it.
    // OG-288: the bindings into the application's MenuRuntime / GS* menus end with the world. OG-398: the
    // application's RetailHud outlives this world's control objects (hudControls), so their binding is released.
    // OG-478: the Menus::Map callees end first (MenuManager::popAll has run: Map::Update's quit, or the quit sequence
    // after the MenuManager stack's last frame).
    menu.bindInGame(nullptr);
    menu.unbindGameLoaded();
    scriptManagerDraw.reset();
    // OG-664: apply the attaches still pending (EventManager::refresh 0x3548d9, which only a raise runs). The AI
    // controllers spawned since the last raise wait there; ~RetailWorldSession runs AIManager::clean 0x3406a9 first,
    // whose detaches refresh applies before those attaches, so the EvPlayer that PlayerTest::stopDriving raises for a
    // seated player in GameObjectManager::Clear would attach the deleted controllers and call them. The original has
    // that order too; the in-game menu's touches raise first, a closed window or an error does not.
    world->host().events().refresh();
    // OG-478: the GS* menu rows and owners stay bound while ~RetailWorldSession's popState loop runs: a GSInGameMenu
    // still on the StateMachine (a quit from its Map state, or the application quit while paused) reaches
    // CHudManager::unlock 0x3235ed (the session's RetailWorldHud, alive until the loop ends) and
    // CameraManager::setTouchScreenInputs 0x331de5 in its dtor 0x2e2885. They are released right after.
    world.reset();
    app.gsMenus().bindWorldRows(nullptr);
    app.gsMenus().bindWorldOwners(nullptr, nullptr, nullptr); // OG-353
    app.gsMenus().bindVideoDriver2D(nullptr);                 // OG-361
    current = nullptr;
    hud.releaseControls();
    // OG-476: CHudManager +0x9c Ammo +0x38 (Ammo::setWeapon 0x325ed5) points at a Weapon of the WeaponManager. The
    // original's WeaponManager is the application's (Application::Init news it into Application +0x50 at 0x2d567c), but
    // GS3DStuff::unload's WeaponManager::clean 0x3311e9 (0x2deab4) deletes both contexts' Weapons (vt+0x10), so the
    // original's pointer dangles too. It is never read there: Ammo::draw2d 0x325f95 is its only reader, and the HUD
    // stays hidden until the next GS3DStuff::ctor shows it, after PlayerTest's switchWeapon has set it again.
    // Natively the WeaponManager is this world's and the HUD frame reads the pointer every frame, shown or not
    // (RetailWorldHud::ammoWeapon), so the application HUD drops it with the world (no weapon, as before any
    // setWeapon).
    hud.ammo.setWeapon(nullptr);
    app.bindScriptManager(nullptr);
    // The late-built views borrow parts of the destroyed session: drop them before the binding they reach.
    playerCombat.source.reset();
    playerRespawn.respawner.reset();
    hudControls.binding.reset();
    scriptManager.reset();
}

// OG-476: Menus::Map::Update 0x2ebb31 (llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so), the branch
// taken when Map +0x68 is set (Map::Notify 0x2e78ad, button 3) and Menus::Confirm::Confirmed 0x2e7385 of
// MenuManager::getState("Confirm") is true. GSInGameMenu::update 0x2e2725 has hidden the HUD before (phase 0 -> 1:
// push("Map"), SetDrawAll(false), CHudManager::hide 0x323d69 at 0x2e2860), and neither GSInGameMenu::dtor 0x2e2885
// (CHudManager::unlock) nor GS3DStuff::dtor 0x2dad05 (empty) shows it again: after the quit the application HUD is
// hidden until the next GS3DStuff::ctor 0x2dbef9 shows it (0x2dbf38). So the next world's RetailHud::bindControls
// (CHudManager::CHudManager builds the controls before any IHud show) holds.
void ApplicationWorld::quitToMainMenu()
{
    auto& session = require("Menus::Map::Update 0x2ebb31 (the quit to the main menu)");
    // 0x2ebb96..0x2ebba4: ScriptManager::getInstance 0x33d361 ->getMission 0x33d08d ->Mission::getState 0x335c99.
    auto* mission = session.host().mission();
    if (!mission)
        throw std::logic_error("Menus::Map::Update 0x2ebb9e: Mission::getState 0x335c99 reads ScriptManager +0x3c, "
                               "which is NULL before GS3DStuff::load step 11's loadMissions.");
    // 0x2ebba6..0x2ebbbc: unless the state is 4, SaveGame game (0x343ff1); game.SampleAndSave(SaveGame::
    // GetDefaultFilename() 0x343f65) 0x344821; ~SaveGame 0x343fd1. The session's SampleAndSave source writes
    // <save dir>/Gangstar2.sav (nothing while no game is loaded, retailSampleAndSave).
    if (mission->getState() != 4) (void)RetailSaveGame(files, session.saveSource()).sampleAndSave();
    // 0x2ebbc0..0x2ebbc8: PlayerTest::GetPlayer 0x300dc9 ->switchContext(0, false) 0x301a75.
    const auto& player = session.player();
    if (!player)
        throw std::logic_error("Menus::Map::Update 0x2ebbc8: PlayerTest::switchContext 0x301a75 on "
                               "PlayerTest::s_player NULL (GS3DStuff::load step 9 has not run).");
    player->switchContext(0, false);
    // 0x2ebbcc..0x2ebbf0: MenuManager::setText(0, -1, 0) 0x2e564d, then setText(1..16, -1, 0).
    auto& manager = menu.menuManager();
    for (int32_t slot = 0; slot <= 16; ++slot) manager.setText(slot, -1, nullptr);
    // OG-478: the AchievementManager singleton outlives GS3DStuff::unload (no unload step reaches it): the menu keeps
    // this world's state for GSMainMenu::ctor's LoadAndApply, which runs over it with no reset.
    menu.adoptAchievements(session.achievementState());
    // 0x2ebbf6: MenuManager::enableAnims(false) 0x2e3f79 (+0x199 = 0; GSMainMenu::update 0x2e2fa9 sets it again).
    manager.animsEnabled = false;
    // 0x2ebbfe: MenuManager::popAll(false) 0x2e6461 (the Confirm and Map states).
    manager.popAll(false);
    // 0x2ebc26: SoundManager::getInstance 0x2d40cd ->endCutscene 0x352a55. The original runs it after the popState
    // loop (0x2ebc04..0x2ebc1c); natively that loop is ~RetailWorldSession's, fused with the unload below, so it runs
    // first here (documented order difference: the popped states' dtors read no cutscene sound state, and unload's
    // SoundManager::clear 0x352750 deletes the SoundManager it reset).
    audio.endCutscene();
    // 0x2ebc04..0x2ebc1c StateMachine::getInstance 0x2d44c5 ->popState 0x2d63f9 while the stack is not empty, then
    // 0x2ebc2a GS3DStuff::unload 0x2de919: quit() (~RetailWorldSession pops the session's states, then releases every
    // world owner in GS3DStuff::tearDown's order, WORLD_LOAD.md; unload's other world steps end with those owners).
    // OG-486: beginUnload makes that teardown run unload's CControlManager::lock and Race::reset first, then
    // ScriptManager::unload 0x33fcb0 (call 0x2de94c) between AIManager::clean and GameObjectManager::Clear, as unload
    // does: the Mission and its conditions go before the objects. Unload's application-owner steps, after the world's (the original
    // runs the first two between SceneNodeManager::tearDown 0x2de964 and freeGameData 0x2de9d2):
    //   0x2de968..0x2de974 CHudManager +0x88 MiniMap (when set) ->deregisterAllForMapTracking 0x329565: the
    //            tracked level objects of the unloaded world leave the application MiniMap, below.
    //   0x2de97c CHudManager::init 0x3235a5: +0xcc = NULL, activeHud (+4) = +8 (the walking HUD), below.
    //   0x2dea58 Map::clean 0x328b10: not modelled, as in Application::Quit (the Map texture ends with the driver).
    //   0x2deaba GSLoading::setGameLoaded(false): the loader's word ends with the session (quit() unbinds it).
    //   0x2deb02..0x2deb2e SoundManager::clear / init / allocBuffers / the volumes: RetailAudio::recreate, below.
    session.beginUnload();
    quit();
    audio.recreate(); // OG-679: the flags (GSInGameMenu's pause), the radio and the car sounds end; what sounds goes on
    hud.minimap().deregisterAllForMapTracking();
    hud.init();
}

RetailWorldSession& ApplicationWorld::require(const char* row)
{
    if (!current)
        throw std::logic_error(std::string("ApplicationWorld: ") + row +
                               " reached with no RetailWorldSession (OG-284: the session is built at the MainMenu "
                               "Continue / New Game load start).");
    return *current;
}

RetailPlayerObject& ApplicationWorld::menuPlayer(const char* row)
{
    auto* player = require(row).player().get();
    if (!player) throw std::logic_error(std::string(row) + ": PlayerTest::GetPlayer 0x300dc9 is NULL.");
    return *player;
}

RetailWeaponManager& ApplicationWorld::menuWeapons(const char* row)
{
    auto* weapons = require(row).weaponManager();
    if (!weapons) throw std::logic_error(std::string(row) + ": Application +0x50 WeaponManager is NULL.");
    return *weapons;
}

bool ApplicationWorld::update(int32_t milliseconds)
{
    // Application::_Update 0x2d4a00: first the registered IUpdatables in registration order (0x2d4a1a loop).
    // InitWin32's TouchScreenWin32 / AccelerometerWin32 come first (not composed: Win32TouchInput is polled by the
    // caller); then Application::Init's CHudManager ctor 0x3253c4 registers its components
    // (regUpdatableComponents 0x32399c: RetailHud::update, whose MenuManager::setText calls apply here), then the
    // EventManager (+0x38, 0x2d56c0: EventManager::update 0x3549e1) and CHudManager (+0x4c, 0x2d56c8:
    // CHudManager::update 0x324399, RetailWorldHud::update over the session ctor's RetailHud::bindInput), then
    // (OG-664) the SoundManager, last: Application::startSoundThread 0x2d446c registers it (0x2d44ac, reached from
    // GSMainMenu::ctor 0x2e302c, after Init's registrations) and GS3DStuff::unload takes it out and registers it at
    // the tail again (0x2deafc / 0x2deb18), so SoundManager::update 0x353175 runs once per frame, with the frame's
    // milliseconds, before the state machine. Then
    // stateMachine->update((double)ms) (vt+8, 0x2d4a38), then MenuManager::update 0x2e4e7d (0x2d4a42, its only
    // caller; GS3DStuff::update 0x2e078d does not call it).
    // OG-358: appRun 0x2d26cc's os::Timer::tick 0x1e0a00 precedes Application::Update (nothing reads the virtual
    // timer between them).
    struct Updating {
        bool& flag;
        explicit Updating(bool& value) : flag(value) { flag = true; }
        ~Updating() { flag = false; }
    } updatingScope(updating); // OG-478 review: see ~ApplicationWorld
    world->virtualTimer().tick();
    const auto elapsed = static_cast<double>(milliseconds);
    std::vector<RetailHudText> texts;
    hud.update(hudFrame(elapsed), texts);
    for (const auto& text : texts) menu.setText(text);
    world->host().events().update(elapsed);
    if (playInput) playInput->beforeHud(elapsed); // OG-677
    world->hud().update(elapsed);
    if (playInput) playInput->afterHud();
    audio.update(elapsed); // OG-664: SoundManager::update 0x353175 (the radio's next track, the slot pass, the voices)
    const bool switched = world->update(elapsed);
    menu.menuManager().update();
    return switched;
}

RetailHud::Frame ApplicationWorld::hudFrame(double elapsedMs)
{
    RetailHud::Frame frame;
    frame.elapsedMs = elapsedMs;
    frame.screenDimensions = app.screenDimensions();
    auto& host = world->host();
    // HealthBar::update 0x328221 / ArmorBar / CarBar::update 0x327735 / Cash::update 0x327bbd: PlayerTest::GetPlayer
    // 0x300dc9 (NULL until GS3DStuff::load step 9).
    const auto& player = world->player();
    frame.playerPresent = player != nullptr;
    if (player) {
        frame.health = player->getHealth();       // Character vt+0x50
        frame.maxHealth = player->getMaxHealth(); // Character vt+0x4c
        const auto context = player->context();
        if (context < 0 || context >= static_cast<std::int32_t>(player->contextArmor.size()))
            throw std::logic_error("ArmorBar::update: PlayerTest +0x1ac context word outside contextArmor (+0x1fc).");
        frame.contextArmor = player->contextArmor[static_cast<std::size_t>(context)];
        frame.playerCash = player->weaponState().cash; // PlayerTest +0x1a4
        // CarBar::update 0x327735: flags240 & 0x400 and the getVehicle thunk; Vehicle::getHealth 0x307b69 (+0x398)
        // and getMaxHealth 0x307b61 (+0x394).
        if (player->flags240() & 0x400) {
            if (const auto seat = player->getVehicle()) {
                const auto& tuning = world->npcVehicles().vehicle(*seat).tuning();
                frame.inVehicle = true;
                frame.vehicleHealth = tuning.health;
                frame.vehicleMaxHealth = tuning.maxHealth;
            }
        }
    }
    frame.weapon = world->hud().ammoWeapon();
    frame.inCinematic = host.inCinematic(); // ScriptManager::isInCinematic 0x33d04d (Message / Reward)
    // WantedMeter::update 0x32c851 / draw2d 0x32c7fd: WantedLevelManager::getInstance +72 / +8.
    auto& wanted = host.wantedInstance();
    frame.wantedLevel = wanted.level;
    frame.wantedCopCount = wanted.copCount;
    // MiniMap::update 0x3294b9 / draw2d 0x32a0f9: the followed object (MiniMap +68, NULL until the load step that
    // sets it), CameraManager getLookAt / getPosition and the tracked LevelObjects.
    if (const auto* followed = world->minimapFollowed()) {
        auto& object = const_cast<RetailLevelObject&>(*followed);
        hudMinimapFollowed.position = {object.getPosition()[0], object.getPosition()[1], object.getPosition()[2]};
        const auto front = object.getFront();
        hudMinimapFollowed.front = {front[0], front[1], front[2]};
        hudMinimapFollowed.speed = object.getSpeed();
        hudMinimapScene.followed = &hudMinimapFollowed;
        const auto& lookAt = camera.lookAt();
        const auto& eye = camera.position();
        hudMinimapScene.cameraLookAt = {lookAt[0], lookAt[1], lookAt[2]};
        hudMinimapScene.cameraPosition = {eye[0], eye[1], eye[2]};
        hudMinimapScene.wantedLevel = wanted.level;
        // The tracked id is the LevelObject itself (retailMinimapObjectId).
        hudMinimapScene.object = [](std::uint64_t id) {
            auto& tracked = *reinterpret_cast<RetailLevelObject*>(static_cast<std::uintptr_t>(id));
            RetailMinimapObject value;
            value.category = tracked.levelCategory(); // LevelObject::s_type[metatype]
            if (value.category == 15) {
                const auto* item = dynamic_cast<const RetailItem*>(&tracked);
                if (!item) throw std::logic_error("MiniMap::draw2d 0x32a0f9: a category-15 object is not an Item.");
                value.itemKind = item->itemType(); // +88
                value.itemUnlocked = item->unlocked(); // Item::unlocked 0x2fc12d
            }
            const auto position = tracked.getPosition();
            value.position = {position[0], position[1], position[2]};
            return value;
        };
        frame.minimap = &hudMinimapScene;
    }
    return frame;
}

void ApplicationWorld::paintHud(const RetailHudDrawList& commands, SessionUiDraws& frame)
{
    // OG-337: each PaintFrame's PaintModule draw2DImage through the driver's 2D quad path, under the
    // s_global_transform RetailHud::draw recorded. OG-361: through the driver's 2D state, with tinted paints
    // (s_global_color), setTransform(ETS_WORLD, identity) (Ammo / Cash::draw2d) and Background::draw2d's
    // draw2DRectangle.
    // OG-752: the retro effect and the map's image are layers of their own in the comparison with the CPU reference.
    const char* part = "HUD";
    const auto layer = [&](const char* name) {
        if (name != part) frame.layer(part = name);
    };
    frame.layer(part);
    for (const auto& command : commands) {
        using Op = RetailHudCommand::Op;
        layer(command.op == Op::external ? "retro effect" : command.op == Op::drawMapImage ? "map image" : "HUD");
        if (command.op == Op::external) {
            if (command.component != hudRetroEffect)
                throw std::logic_error("Application::_Draw 0x2d4fe1: CHudManager component +" +
                                       std::to_string(command.component) + "'s draw2d is not ported.");
            // RetroEffect::draw2d 0x32abe8 (OG-695, retail_retro_effect.h).
            const auto* element = hud.component(hudRetroEffect);
            if (!element) throw std::logic_error("RetroEffect::draw2d 0x32abe8: CHudManager +132 is missing.");
            retroEffect.draw2d(*element, menu.menuHost().menuFXStack(), random, driver2D, app.driver().orientation.ortho,
                               frame);
            continue;
        }
        // OG-407: MiniMap::draw2d 0x32a0f9's Map::draw 0x328c49 draws Map +0, the application video driver's texture
        // Map::setMap loaded (RetailVideoDriverTextures, by identity).
        const Image* mapTexture = nullptr;
        if (command.op == Op::drawMapImage)
            if (const auto* texture = app.driver().textures.texture(command.texture)) mapTexture = &texture->image;
        driver2D.execute(hudSprite, hudAtlas, command, "Application::_Draw 0x2d4fe1 (HUD)", mapTexture);
    }
}

void ApplicationWorld::drawOverlays(SessionUiDraws& frame)
{
    // OG-740: the picture is the surface; the 2D projection is made from the device screen (beginScene2D 0x2c9400 reads the
    // driver's screen size), so every layer below keeps its 569 x 320 coordinates. MenuManager::draw's viewport is the
    // device screen too, and MenuRuntime::record stretches the movie over the picture.
    const auto deviceScreen = app.screenDimensions();
    const RetailDriver2DScreen screen{deviceScreen[0], deviceScreen[1]};
    // Application::_Draw 0x2d4fe1, after the scene drawables: beginScene2D (vt+0x28), then the HUD drawables list
    // (+0x14, draw2d vt+0xc: CHudManager's components in regDrawableComponents 0x323be8 order).
    struct Scene2D {
        RetailVideoDriver2D& driver;
        ~Scene2D() { driver.endScene2D(); }
    } scene2D{driver2D};
    driver2D.beginScene2D(frame, screen);
    hudDrawn = hud.draw(hudFrame(0), app.spriteGlobals());
    paintHud(hudDrawn, frame);
    // StateMachine::draw2d (vt+0x10): the top states' draw2d (the GS* states' draw2DRectangle through driver2D).
    frame.layer("states");
    app.stateMachine().draw2d();
    // OG-741: GSFailure::draw2d's rectangle and animation, which the session records (StateMachine::draw2d 0x2d64cd draws
    // the top state only, so nothing of another state belongs over them).
    frame.layer("failure");
    scriptManagerDraw->drawFailure(world->takeFailureDraws());
    // ScriptManager::draw 0x33fe71 (OG-354, retail_script_manager_draw.h).
    frame.layer("script manager");
    scriptManagerDraw->draw();
    driver2D.endScene2D();
    // endScene2D (vt+0x2c), then MenuManager::draw 0x2e4695: nothing while every widget is hidden (+0xc4) and no
    // text is visible (+0x194); the Map state (+0x44) draws _drawMap 0x2e6ab1; else RenderFX SetOrientation(0),
    // SetViewport(0, 0, w, h), Render.
    auto& manager = menu.menuManager();
    if (manager.allWidgetsHidden && manager.visibleTextCount == 0) return;
    if (manager.mapView != 0) {
        // OG-478: 0x2e46b8..0x2e4762: beginScene2D (vt+0x28), Map::draw 0x328c49 (the HUD's Map singleton), then
        // _drawMap 0x2e6ab1 when MenuManager::getDepth() == MenuFX::GetState("Map")->GetDepth() (MenuState +0x64),
        // endScene2D (vt+0x2c) and glFlush; RenderFX's render follows as on every other frame.
        driver2D.beginScene2D(frame, screen);
        RetailHudDrawList mapDraw;
        hud.map().draw(mapDraw);
        auto& host = menu.menuHost();
        if (host.depth() == host.stateDepth("Map")) {
            auto& session = require("MenuManager::_drawMap 0x2e6ab1");
            retailMenuDrawMap(manager.map, hud.map(), hud.minimap(), hud.targetMarker(), hudSprite,
                              session.host().wantedInstance().level, [](std::uint64_t id) {
                                  // The tracked id is the LevelObject itself (retailMinimapObjectId), as hudFrame's.
                                  auto& tracked = *reinterpret_cast<RetailLevelObject*>(static_cast<std::uintptr_t>(id));
                                  RetailMinimapObject value;
                                  value.category = tracked.levelCategory(); // LevelObject::s_type[metatype]
                                  if (value.category == 13) {
                                      value.itemUnlocked = tracked.enabled(); // Shop::unlocked 0x305cc5: +4 & 1
                                  } else if (value.category == 15) {
                                      const auto* item = dynamic_cast<const RetailItem*>(&tracked);
                                      if (!item)
                                          throw std::logic_error("MenuManager::_drawMap 0x2e6ab1: a category-15 "
                                                                 "object is not an Item.");
                                      value.itemKind = item->itemType();      // +0x58
                                      value.itemUnlocked = item->unlocked();  // Item::unlocked 0x2fc12d
                                  }
                                  const auto position = tracked.getPosition();
                                  value.position = {position[0], position[1], position[2]};
                                  return value;
                              },
                              mapDraw);
        }
        paintHud(mapDraw, frame);
        driver2D.endScene2D();
    }
    frame.layer("menu");
    menu.record(frame);
}

RetailPlayerObject& ApplicationWorld::GSMenuRows::player(const char* callee)
{
    const auto& value = w.require(callee).player();
    if (!value)
        throw std::logic_error(std::string(callee) + ": PlayerTest::GetPlayer 0x300dc9 is NULL before GS3DStuff::load "
                                                     "step 9.");
    return *value;
}

RetailVehicle* ApplicationWorld::GSMenuRows::playerVehicle()
{
    const auto seat = player("PlayerTest::getVehicle 0x301231").getVehicle();
    if (!seat) return nullptr;
    return &w.require("PlayerTest::getVehicle 0x301231").npcVehicles().vehicle(*seat);
}

void ApplicationWorld::GSMenuRows::subPlayerCash(std::int32_t amount)
{
    RetailWorldMissionFlowSessionBinding session{
        [this]() -> RetailWorldSession& { return w.require("PlayerTest::subCash 0x30189d"); }};
    retailWorldPlayerSubCash(session, amount);
}

void ApplicationWorld::TextureFiltering::setMaterialFiltering(RetailActorSceneNode& node, bool bilinear, bool trilinear)
{
    auto* context = w.require("GS3DStuff::SetMaterialFiltering 0x2dc4a9").playerContextHost();
    if (!context)
        throw std::logic_error("GS3DStuff::SetMaterialFiltering 0x2dc4a9 before GS3DStuff::load step 9: the ITexture "
                               "filter owner is the session's RetailWorldPlayerContext (PlayerTest(b2World*) "
                               "0x303701).");
    context->setMaterialFiltering(node, bilinear, trilinear);
}

void ApplicationWorld::ReloadSound::playReloadSound(RetailWeapon& weapon)
{
    w.require("Weapon::playReloadSound 0x330acd").npcHost().weaponState(weapon).playReloadSound(weapon);
}

RetailCharacterCombatContext ApplicationWorld::PlayerCombat::playerCombat(RetailTargetEntity& player)
{
    if (!source) {
        auto& s = w.require("PlayerTest combat context (K05)");
        auto* frame = s.playerFrame();
        if (!frame)
            throw std::logic_error("PlayerTest combat context (K05) before GS3DStuff::load step 9: the session's "
                                   "RetailWorldPlayerFrame does not exist yet.");
        auto* script = s.playerScript();
        if (!script)
            throw std::logic_error("PlayerTest combat context (K05) before GS3DStuff::load builds the K07 player "
                                   "script part (Character::positionInVehicle 0x2f4a79).");
        source = std::make_unique<RetailWorldPlayerCombat>(RetailWorldPlayerCombatOwners{
            s.characterCombat(), s.characterGlobals(), s.combatGlobals(), *frame, s.npcHost(), *script});
    }
    return source->playerCombat(player);
}

void ApplicationWorld::PlayerRespawn::respawn()
{
    if (!respawner) {
        auto& s = w.require("PlayerTest::Respawn 0x3049e5");
        respawner = std::make_unique<RetailWorldPlayerRespawn>(
            RetailWorldPlayerRespawnOwners{owners, s.scriptObjects(), s.playerWeaponHost()});
    }
    respawner->respawn();
}

void ApplicationWorld::HudControls::bind(const RetailSprite& sprite, TouchScreenBase& screen, RetailEventManager& events,
                                         RetailDrivingControlHandler& driving)
{
    stick.emplace(sprite, 0, 1, screen, events);
    wheel.emplace(sprite, 115, screen, events);
    slide80.emplace(sprite, 100, 101, RetailSlideControl::vertical, screen, events);
    slide84.emplace(sprite, 102, 103, RetailSlideControl::horizontal, screen, events);
    binding.emplace(*stick, *wheel, *slide80, *slide84, driving);
    drawables.emplace(*stick, *wheel, *slide80, *slide84);
}

RetailWorldHudControlBinding& ApplicationWorld::HudControls::bound(const char* callee)
{
    if (!binding)
        throw std::logic_error(std::string(callee) + ": the CHudManager controls and CControlManager +8 exist with the "
                                                     "world session's EventManager / CControlManager (OG-284).");
    return *binding;
}
