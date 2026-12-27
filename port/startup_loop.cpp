#include "startup_loop.h"

#include "application_input.h"
#include "application_world.h"
#include "intro_movie.h"
#include "menu_navigation.h" // OG-705
#include "menu_runtime_fx.h"
#include "menu_swf.h"
#include "menu_runtime.h"
#include "private_desktop.h"
#include "retail_application.h" // OG-319
#include "retail_audio.h"
#include "retail_constants.h"
#include "retail_libgcc.h"
#include "retail_mission.h"
#include "retail_random48.h" // OG-332
#include "retail_save.h"
#include "session_frame_renderer.h"
#include "session_smokes.h"
#include "startup_logo.h"
#include "startup_movie_skip.h"
#include "StateMachine.h"
#include "vulkan_device.h"
#include "win32_touch.h"
#include "window_pause.h"
#include "world_host_save.h" // OG-395: RetailApplication::preferences (RetailWorldPreferences)
#include "world_session.h"

#include <shellapi.h> // OG-481: ShellExecuteW (launchTwitter)

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
class StartupFrame final : public StateBase {
public:
    explicit StartupFrame(std::function<void()> draw, double duration = 0)
        : drawFrame(std::move(draw)), remaining(duration) {}

    void draw(const StateMachine*) override { drawFrame(); }
    void update(StateMachine* machine) override { remaining -= machine->getTimeStamp(); }
    bool finished() const { return remaining <= 0; }

private:
    std::function<void()> drawFrame;
    double remaining;
};

void presentImages(HWND window, const StartupLogo* logo, IntroMovie* movie, const Image& image, bool smokeTest,
                   const SplashFrames* splash = nullptr, Win32TouchInput* touch = nullptr,
                   ResourceFileSystem* assets = nullptr, RetailLanguage language = RetailLanguage::english,
                   const SessionSmokeOptions& smokes = {}, WindowPause* windowPause = nullptr)
{
    const bool openingSmokeTest = smokes.openingSmokeTest, menuKeysTest = smokes.menuKeysTest;
    // A background (automated) run's window never activates and is on a desktop of its own (main.cpp
    // backgroundWindowRequested; OG-749).
    const bool automated = automatedWindow(window);
    if (automated) {
        if (!onPrivateDesktop()) throw std::logic_error("presentImages: an automated run's window is on the user's desktop.");
        ShowWindow(window, SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(window, SW_SHOW);
    }
    Vulkan vk;
    vk.window = window;
    if (const char* faults = std::getenv("OPENGANGSTAR_VULKAN_FAULTS")) vk.faults = VulkanFaults(faults);
    SessionPicture picture(vk); // OG-752, OG-755
    // OG-648: the first device, surface and swapchain are made as a lost one is; not before the window has an area
    // (a program that is started minimised).
    vk.loss = VulkanRecovery::device;
    if (!waitForVulkan(vk)) return;
    const auto& info = vk.info; // the swapchain's, as it is at each use: prepareFrame makes a new one when the window has changed
    VkPhysicalDeviceProperties adapter{};
    VK_CALL(vkGetPhysicalDeviceProperties)(vk.gpu, &adapter);
    // OG-755: a bitmap of the splash movie, whose stage is stretched over the whole window (MENUS.md "The pictures before the
    // world").
    const auto drawSplash = [&](SessionUiDraws& frame, const SplashLayer& layer, float opacity, bool blended) {
        const auto& shape = layer.shape;
        const float x = float(frame.width()) / float(splash->width), y = float(frame.height()) / float(splash->height);
        frame.image(layer.texture, float(shape.x) * x, float(shape.y) * y, float(shape.right) * x, float(shape.bottom) * y,
                    opacity, blended,
                    std::array<float, 4>{float(shape.x - shape.textureX), float(shape.y - shape.textureY),
                                         float(shape.right - shape.textureX), float(shape.bottom - shape.textureY)},
                    shape.repeats);
    };
    const auto drawImage = [&] {
        prepareFrame(vk); // OG-648: the frame gets the new window's size
        auto& frame = picture.begin(0xff000000u);
        frame.layer(splash ? "splash" : "preview");
        if (splash) drawSplash(frame, splash->showLayer, 1, false);
        else frame.image(image, 0, 0, float(frame.width()), float(frame.height()), 1, false);
        picture.show(nullptr, nullptr);
        std::cout << "Presented image with x86-64 Vulkan on " << adapter.deviceName << ".\n" << std::flush;
    };
    // Application::LogoUpdate counts 100 frames. Use the retail game loop's frame rate.
    double logoDuration = 0;
    int32_t retailFrameRate = 30;
    if (logo) {
        const auto system = readRetailConstants(*assets, "system_pycst.bin");
        retailFrameRate = retailInteger(system, "GameLoop", "FramePerSecond");
        if (retailFrameRate <= 0) throw std::runtime_error("Invalid retail game loop frame rate.");
        logoDuration = 100.0 * 1000 / retailFrameRate;
    }
    // OG-319: the game start path (assets and the Win32 touch screen) is Application::InitWin32 0x2d5821:
    // RetailApplication owns the application StateMachine (Application +0x40), the StringManager (+0x44)
    // and the GS* menu callees, and leaves GS3DStuff's orientation at InitWin32's SetOrientation(GetOrientation()).
    // The --texture preview is not the game application and keeps a local StateMachine.
    // OG-367: appInit 0x2d2758 creates the device (createDevice 0x2d27ce) before Application::InitWin32 0x2d27e2: the
    // CIrrDeviceWin32 ctor's CIrrDeviceStub ctor (0x1df7e2) runs os::Timer::initTimer 0x1e095c (0x1deda8) ->
    // initVirtualTimer 0x1e0938 (StaticTime = StartRealTime = getRealTime(); the other statics keep .bss 0 / speed
    // .data 1.0f). The device clock is os::Timer::getRealTime's wall clock (RetailWallClockTimer, OG-345); the smokes
    // inject RetailSimulatedClock (0 ms). The process's one virtual timer starts here and lives as long as the device:
    // every ApplicationWorld / RetailWorldSession borrows it (RetailWorldSessionOwners::virtualTimer).
    RetailWallClockTimer wallClock;
    RetailSimulatedClock smokeClock;
    RetailScenePoolTimer& deviceClock = smokeTest || openingSmokeTest ? static_cast<RetailScenePoolTimer&>(smokeClock)
                                                                      : wallClock;
    std::optional<RetailVirtualTimer> deviceVirtualTimer;
    if (assets && touch) deviceVirtualTimer.emplace(deviceClock);
    std::optional<RetailApplication> application;
    if (assets && touch)
        // OG-508: Application::GetScreenDimensions 0x2d483d is the device screen appInit 0x2d2758 created
        // (retail_device_screen.h), the touch screen's size.
        application.emplace(RetailApplicationOwners{*assets, *touch, language,
                                                    {std::int32_t(touch->getRightBound()) + 1,
                                                     std::int32_t(touch->getBottomBound()) + 1}});
    // OG-398: Application::Init 0x2d56a8's CHudManager, application lifetime (Preferences::SampleAndSave reads its
    // +0x18 / +0x1c on the main menu too).
    std::optional<ApplicationHud> applicationHud;
    if (application) {
        applicationHud.emplace(*assets);
        // OG-508: the HUD is painted and touched 1:1 on the application's screen (the device screen); nothing shifts.
        application->bindHud(&applicationHud->hud);
    }
    // OG-679: SoundManager::getInstance 0x2d40cd, application lifetime: the splash, the main menu and every ApplicationWorld
    // play on it. GLMediaPlayer's System.currentTimeMillis is the smokes' simulated clock, which their frames advance (OG-411),
    // the steady_clock otherwise. Automated runs are silent: the players run on, with zeros (the movie's sound too, below).
    std::optional<RetailAudio> applicationSound;
    if (application) {
        RetailScenePoolTimer* mediaClock = nullptr;
        if (smokeTest || openingSmokeTest) mediaClock = &smokeClock;
        applicationSound.emplace(*assets, mediaClock);
        if (automated || smokeTest || openingSmokeTest) applicationSound->muteOutput();
        application->bindSoundManager(&*applicationSound); // OG-398
        // OG-647: Application::Init 0x2d5732 Preferences::LoadAndApply: the steering and throttle modes on the
        // application's CHudManager, the tutorials flag, the bus volumes, before the first sound. MenuRuntime's constructor
        // reports a damaged file; the blocks before the damage are applied here.
        (void)application->loadPreferences(*assets);
    }
    // A sound that cannot play (no output device) is reported and the application goes on.
    const auto playOnApplication = [&](const auto& call) {
        try {
            call(*applicationSound);
        } catch (const std::runtime_error& error) {
            std::cerr << error.what() << '\n';
        }
    };
    // OG-332 / OG-345: the process's one libc lrand48 stream. The ApplicationWorld (its RetailWorldSession and
    // AIManager) borrows it. Application::Init
    // 0x2d56da..0x2d56ea seeds it once: srand48(device->getTimer()->getRealTime()), os::Timer::getRealTime's wall
    // clock (RetailWallClockTimer). The smokes inject a simulated device clock (RetailSimulatedClock, 0 ms at Init)
    // so their draws are reproducible.
    RetailRandom48 gameRandom48;
    if (application)
        retailApplicationSeedRandom48(gameRandom48, deviceClock);
    StateMachine previewMachine;
    StateMachine& machine = application ? application->stateMachine() : previewMachine;
    // OG-284b: GSLoading::draw 0x2e2d45 paints through the application's RetailApplicationLoadingScreen
    // (RetailApplication::loadingScreen, a world session's RetailWorldSessionOwners::loadingScreen). A
    // StateMachine::draw that completed one presents it: Application::_Draw's clear (setClearColor(SColor(255, 0,
    // 0, 0)), clearBuffers(3), 0x2d501e..0x2d5046) at GetScreenDimensions 0x2d483d, then the list's draw2DImage
    // calls (rasterize; ./splash.bsprite is authored for 568 x 320). _Draw's other layers (scene / HUD drawables,
    // ScriptManager::draw 0x2d509e, MenuManager::draw 0x2d50bc) are not composed with it. OG-337:
    // rasterize paints through the driver's 2D quad path (GL_LINEAR under Application::Init's s_global_transform);
    // the frame is presented 1:1 (no second filter).
    // OG-288: with the application's world session the whole Application::_Draw 0x2d4fe1 is composed
    // and presented every drawn frame: isDrawable, the black clear, ISceneManager update (0x2d5054; OG-358:
    // RetailWorldSessionBoundary::updateScene, whose root walk stops strictly), ISceneManager drawAll (Application
    // +0x68; OG-377: RetailSceneManager::drawAll, whose first unported row throws), StateMachine::draw (the scene drawables list +0xc; GSLoading's list rasterised),
    // then ApplicationWorld::drawOverlays (HUD drawables, StateMachine::draw2d, ScriptManager::draw, MenuManager::draw).
    // OG-385: the MenuRuntime (MenuManager::getInstance) is declared first so that it outlives the ApplicationWorld
    // that borrows it on every exit path; the quit sequence (quitApplication) releases both in Application::Quit's
    // order.
    std::unique_ptr<MenuRuntime> menu;
    std::unique_ptr<ApplicationWorld> applicationWorld;
    // OG-478: the world Menus::Map::Update's quit ended inside its own ApplicationWorld::update (MenuManager::update),
    // destroyed once that update has returned (updateWorld).
    std::unique_ptr<ApplicationWorld> retiredWorld;
    // OG-286b: the 3D frame of the ApplicationWorld's session (built at its first recorded draw, released
    // before the world).
    std::unique_ptr<SessionFrameRenderer> sessionFrame;
    SessionFrameRenderer::Result sessionFrameResult;
    // OG-648: a lost device takes the session's renderer with it; the next frame builds another from the session.
    struct SessionFrameOwner final : VulkanOwner {
        SessionFrameOwner(Vulkan& vk, std::unique_ptr<SessionFrameRenderer>& frame) : vk(vk), frame(frame)
        {
            vk.owners.push_back(this);
        }
        ~SessionFrameOwner() { vk.owners.erase(std::find(vk.owners.begin(), vk.owners.end(), this)); }
        void releaseTargets() override {} // its target is the session's picture, an owner before this one (OG-752)
        void buildTargets() override
        {
            if (frame) frame->target();
        }
        void releaseDevice() override
        {
            if (!frame) return;
            state = frame->driverState();
            frame.reset();
        }
        void rebuildDevice() override {}
        Vulkan& vk;
        std::unique_ptr<SessionFrameRenderer>& frame;
        std::optional<SessionFrameRenderer::DriverState> state;
    } sessionFrameOwner{vk, sessionFrame};
    const auto drawState = [&] {
        prepareFrame(vk); // OG-648: before anything is drawn with the device
        if (!application) {
            machine.draw();
            return;
        }
        if (applicationWorld) {
            if (!machine.isDrawable()) return;
            // OG-740: the picture is the whole surface; the 2D layers keep the device screen's coordinates.
            const auto [screenWidth, screenHeight] = application->screenDimensions();
            auto& frame = picture.begin(0xff000000u);
            // 0x2d5048..0x2d5054: after the clear, the scene manager vt+0xc8 update(-123456.0f, false)
            // (CCustomSceneManager::update 0x2d7179) runs on every drawn frame, before the drawAll test (OG-358).
            auto& session = applicationWorld->session();
            session.boundary().updateScene(-123456.0f, false, session.virtualTimer());
            // 0x2d5058..: Application +0x68 set: the scene manager's vt+0xc4 drawAll(NULL) (CCustomSceneManager::drawAll
            // 0x2d87a9, OG-377) on the session's RetailSceneManager. Its driver rows land in the application's
            // RetailVideoDriverState; the first unported registration or render throws naming the original.
            if (application->drawAll())
                session.boundary().sceneManager().drawAll(session.boundary().sceneDrawAllHost());
            // OG-286b: the 3D frame. Every driver record this frame's drawAll (and anything before it since
            // the last frame) made is taken and drawn in the driver's call order into the cleared picture, under the
            // later _Draw layers. OG-286c: every record kind has a consumer (batch, city mesh, actor mesh, actor skin,
            // vertex and bullet trace draws); a record the consumer cannot place faithfully throws naming the original.
            sessionFrameResult = {};
            {
                const auto& driver = session.boundary().driver();
                const bool recorded = !driver.callOrder.empty() || !driver.batchDraws.empty() ||
                                      !driver.vertexDraws.empty() || !driver.meshDraws.empty();
                if (recorded || (sessionFrame && &sessionFrame->owner() == &session)) {
                    if (!sessionFrame || &sessionFrame->owner() != &session) {
                        sessionFrame.reset();
                        sessionFrame = std::make_unique<SessionFrameRenderer>(vk, *assets, session, picture);
                        if (const auto state = std::exchange(sessionFrameOwner.state, std::nullopt);
                            state && state->owner == &session)
                            sessionFrame->restore(*state);
                    }
                    sessionFrameResult = sessionFrame->prepare();
                }
            }
            auto& loading = application->loadingScreen();
            const auto drawn = loading.completedDraws();
            machine.draw();
            frame.layer("loading screen");
            if (loading.completedDraws() != drawn)
                loading.rasterize(frame, application->driver().orientation.ortho, {screenWidth, screenHeight});
            applicationWorld->drawOverlays(frame);
            if (vk.loss == VulkanRecovery::device) { // OG-648: lost while a texture was uploaded: the frame has no picture
                ++vk.frame;
                return;
            }
            std::function<void(VkCommandBuffer)> scene;
            if (sessionFrameResult.drawn) scene = [&](VkCommandBuffer command) { sessionFrame->record(command); };
            // OPENGANGSTAR_FRAME_DUMP: the latest frame of the session with its 2D layers (menu_session.bmp, OG-407), and before
            // them (menu_session_3d.bmp). OG-705: and the pause menu's, over which the world does not draw.
            picture.show(scene, sessionFrameResult.drawn || menuKeysTest ? "session" : nullptr);
            return;
        }
        auto& loading = application->loadingScreen();
        const auto drawn = loading.completedDraws();
        machine.draw();
        if (loading.completedDraws() == drawn) return;
        const auto [width, height] = application->screenDimensions();
        auto& frame = picture.begin(0xff000000u);
        frame.layer("loading screen");
        loading.rasterize(frame, application->driver().orientation.ortho, {width, height});
        picture.show(nullptr, nullptr);
    };
    // OG-755: the main menu before the world: its background, and the movie as in the game.
    const auto drawMainMenu = [&](const char* dump) {
        prepareFrame(vk); // OG-648
        auto& frame = picture.begin(0xff000000u);
        frame.layer("menu background");
        drawSplash(frame, splash->backgroundLayer, 1, false);
        frame.layer("menu");
        menu->record(frame);
        picture.show(nullptr, dump);
    };
    StartupFrame* logoFrame = nullptr;
    std::optional<MovieFrame> nextFrame;
    std::optional<MovieFrame> currentFrame;
    double movieTime = 0;
    unsigned displayedFrames = 0;
    bool introFinished = false;
    // OG-763 (STATE_MACHINE.md "The input before the menu").
    StartupMovieSkip movieSkip;
    bool movieSkipDrawn = false;
    StartupSplashTap splashTap;
    // MyVideoView plays intro.mp4 beside the native application.
    const auto moviePlays = [&] {
        return logo && !logoFrame && !introFinished && !menu && !applicationWorld;
    };
    // OG-385: Application::Quit 0x2d4cd0, the application's quit sequence at the end of the Win32 message loop (WM_QUIT;
    // the opening smoke runs it too, after its recorded frames, so the sequence is exercised),
    // in the original's order (llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so):
    //   0x2d4cda GSLoading::isGameLoaded; when loaded and Mission::getState() != 4, SaveGame::SampleAndSave(
    //            GetDefaultFilename()) (0x2d4dfc..0x2d4e26): RetailApplication::saveOnQuit (OG-739), which the end of the
    //            message loop calls before this. The smokes end without it: no player closed their window.
    //   0x2d4ce6 Application::stopSoundThread 0x2d4440 (when +0x98: the sound thread stop, SoundManager::stopLowFpsMusic,
    //            +0x98 = 0) and 0x2d4cf4 UnRegisterForUpdate(SoundManager): SoundManager::update (OG-664) is a call in
    //            ApplicationWorld::update, which does not run after this.
    //   0x2d4cfe AchievementManager::clear 0x345e54 (the achievement arrays): documented gap, the native
    //            RetailAchievementState is the world session's and is released with it below.
    //   0x2d4d0a..0x2d4d1a popState while the StateMachine is not empty, then 0x2d4d1c GS3DStuff::tearDown 0x2df418:
    //            ApplicationWorld::quit (~RetailWorldSession: the popState loop over the session's states, then the
    //            session's tearDown steps, WORLD_LOAD.md "GS3DStuff::tearDown order").
    //   tearDown's application-level steps, in their relative order. Their owners are the application's, which outlive
    //   the session, so each runs after the session's remaining steps: the original runs 0x2df44a between
    //   ScriptManager::tearDown and the lightsNodes, so natively the session's steps from 0x2df44e to 0x2df50a run
    //   with the MenuRuntime still alive (documented order difference; the original's MenuManager has no MenuFX then):
    //   0x2df44a MenuManager::tearDown 0x2e6148 (the rental entries, MyMenuFX::ClearStates, the +0x1a4 widgets, delete
    //            MenuFX +0xbc, RenderFX::Finalize, the s_textures removeTexture loop): the MenuRuntime's destructor,
    //            after RetailApplication::bindMenu(nullptr) (MenuManager::getInstance is not reached after Quit).
    //   0x2df514 Map::clean 0x328b10 (driver removeTexture(+0), +0 = NULL), 0x2df518 CarSounds::Clean 0x35020c
    //            (SoundFade::Clean, CarSounds::UnregisterCallbacks), 0x2df522 SoundManager::clear 0x352750 (delete the
    //            SoundManager, s_instance = NULL): OG-679 the application's RetailAudio, released with presentImages'
    //            locals; appDeinit's nativeStopAllSounds is the stopAll at the end of the sequence. OG-398: the Map is the application RetailHud's
    //            (RetailHud::map(), ApplicationHud). OG-407: its +0 (RetailMapState::texture) is the driver texture
    //            the Player context's Map::setMap loaded; Map::clean's removeTexture(+0) / +0 = NULL is not
    //            modelled: the texture ends with the application driver, the RetailMapState with presentImages.
    //   0x2d4d20.. the Application owners (+0x3c .. +0x38, Vehicle::UnRegisterCarSoundsCallbacks 0x308398, the device
    //            +0x24, FileManager::Destroy): presentImages' remaining locals (RetailApplication, the touch screen,
    //            the resource file system, the Vulkan device) as the function returns.
    //   OG-398: the application's bindings into the menu runtime (bindMenu, bindSoundManager, bindPreferences) end
    //   before it dies on every path.
    const auto quitApplication = [&] {
        if (applicationSound) applicationSound->stopSoundThread(); // 0x2d4ce6
        sessionFrame.reset(); // OG-286b: the 3D frame borrows the world's session
        if (applicationWorld) applicationWorld->quit();
        if (application) {
            application->bindMenu(nullptr, nullptr);
            application->bindSoundManager(nullptr);
        }
        if (menu) menu->bindPreferences(nullptr); // OG-395
        if (menu) menu->bindPreferenceTarget(nullptr); // OG-479
        retiredWorld.reset(); // OG-478: a world a quit to the menu ended (only left by an exception out of its update)
        menu.reset(); // MenuManager::tearDown 0x2e6148
        applicationWorld.reset(); // Map::clean 0x328b10, CarSounds::Clean 0x35020c
        if (applicationSound) applicationSound->stopAll(); // appDeinit: nativeStopAllSounds
        if (application) application->bindHud(nullptr);
    };
    // OG-476: the in-game menu's quit to the main menu: Menus::Map::Update 0x2ebb31's confirmed
    // branch (ApplicationWorld::quitToMainMenu: the quit save, the MenuManager steps, the popState loop,
    // SoundManager::endCutscene, GS3DStuff::unload), then StateMachine::switchState<GSMainMenu> 0x2e3771 (0x2ebc36):
    // GSMainMenu::ctor 0x2e2ff5 over the application's MenuManager (TouchScreenBase::clear, the menu's
    // SaveGame::LoadAndApply, push("MainMenu", true), MenuRuntime::enterMainMenu). The application, its CHudManager
    // and MenuManager stay; a later Continue or New Game builds the next ApplicationWorld over them. OG-478: it is the
    // ApplicationWorld's quit owner (bindQuitToMainMenu), reached from Menus::Map::Update inside the world's
    // MenuManager::update, as the original's switchState<GSMainMenu> runs inside Map::Update (0x2ebc36). The world
    // object outlives that update (retiredWorld).
    const auto quitToMainMenu = [&] {
        if (!applicationWorld || !menu || !application)
            throw std::logic_error("OG-476: the quit to the main menu needs the retail session's world and menu runtime.");
        sessionFrame.reset(); // OG-286b: the 3D frame borrows the world's session
        applicationWorld->quitToMainMenu();
        sessionFrameOwner.state.reset(); // OG-648: the next session may get this one's address
        retiredWorld = std::move(applicationWorld);
        application->touchScreen().clear(); // GSMainMenu::ctor 0x2e3000: TouchScreenBase::clear 0x34c399
        touch->clearMenuPointerEvents();
        menu->enterMainMenu();
        touch->startMenuPointer();
    };

    double nextMenuFrame = 0;
    std::optional<double> fadeTime;
    size_t shownFadeFrame = 0;
    const auto showSplash = [&] {
        machine._switchState(new StartupFrame(drawImage));
        drawState();
    };
    const auto drawMovieFrame = [&] {
        prepareFrame(vk); // OG-648: the movie is fitted into the new window
        auto& frame = picture.begin(0xff000000u);
        const auto& pixels = currentFrame->image;
        const double scale = std::min(double(frame.width()) / pixels.width, double(frame.height()) / pixels.height);
        const auto width = std::max(1u, uint32_t(pixels.width * scale));
        const auto height = std::max(1u, uint32_t(pixels.height * scale));
        const auto left = (frame.width() - width) / 2, top = (frame.height() - height) / 2;
        frame.layer("intro movie");
        frame.image(pixels, float(left), float(top), float(left + width), float(top + height), 1, false);
        if (movieSkip.shown()) {
            const auto [screenWidth, screenHeight] = application->screenDimensions();
            frame.layer("intro movie's skip button");
            movieSkip.draw(frame, float(screenWidth), float(screenHeight));
        }
        movieSkipDrawn = movieSkip.shown();
        picture.show(nullptr, movieSkipDrawn ? "intro_skip" : nullptr);
    };
    const auto showMovieFrame = [&] {
        drawMovieFrame();
        if (++displayedFrames == 1)
            std::cout << "Presented first intro.mp4 frame through Vulkan.\n" << std::flush;
    };
    if (logo) {
        if (!application)
            throw std::logic_error("Application::LogoDraw 0x2d4a6c runs after Application::Init: no application.");
        logoFrame = new StartupFrame([&] {
            // OG-337: LogoDraw's white clear and PaintFrame through the driver's 2D quad path under the
            // application's s_global_transform.
            // OG-508: on the device screen (Application::GetScreenDimensions), shown over the whole surface.
            const auto [screenWidth, screenHeight] = application->screenDimensions();
            auto& frame = picture.begin(0xffffffffu);
            frame.layer("logo");
            drawStartupLogo(*logo, frame, application->spriteGlobals(), application->driver().orientation.ortho,
                            {screenWidth, screenHeight});
            picture.show(nullptr, nullptr);
            std::cout << "Presented Gameloft startup sprite.\n" << std::flush;
        }, logoDuration);
        machine._switchState(logoFrame);
    } else {
        machine._switchState(new StartupFrame(drawImage));
    }
    drawState();
    // OG-284: Application::Update over the application's world session. Application::_Update takes the
    // device clock's int milliseconds (the fraction is carried to the next frame), runs ApplicationWorld::update
    // (StateMachine::update, MenuManager::update), and Application::_Draw's StateMachine::draw (drawState) is
    // skipped on the update whose top state changed. Application::Update 0x2d515c / 0x2d5168 compares the
    // StateMachine's top state pointer around _Update. OG-481: that compare reads retailStateMachineTop (the top
    // RetailApplication's key routing reads), so a GS* push / pop on the application StateMachine (GSInGameMenu,
    // GSBustedMenu, ...) skips its change frame too, as the session's GSLoading -> GS3DStuff switch does.
    double applicationClock = 0;
    // OG-479: the Android hardware keys (wrapper.cpp appOnKeyDown / appOnKeyUp ->
    // Application::appKeyPressed 0x2d4709 / appKeyReleased 0x2d45ad -> ProcessKeyEvent 0x2d40fd): Win32TouchInput
    // queues Esc / gamepad B as KEYCODE_BACK and the Applications key / gamepad Start as KEYCODE_MENU from the game
    // window's messages only; each runs here, before the Application::Update it precedes, and its touch goes through
    // the same left-button path as a mouse click (postEventFromUser's MouseInputEvent). GSMainMenu (kind 18) is the
    // menu runtime's main menu: the port runs it without a GSMainMenu state on the application StateMachine.
    if (application) {
        touch->startAndroidKeys();
        application->bindKeyOwners(RetailApplicationKeyOwners{
            [&] { return menu && !applicationWorld; },
            // bIsInCutscene is the world's word; without a world (the main menu) the cutscene the world ended is over.
            [&] { return applicationWorld && applicationWorld->inCutscene(); },
            [&](std::int16_t x, std::int16_t y, bool pressed) {
                // The touch screen point back to the client area Win32TouchInput maps onto it (clientPoint: the
                // middle of the client pixels it maps onto the point).
                RECT client{};
                if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) return;
                const POINT clientAt = touch->clientPoint(x, y, client);
                const auto at = MAKELPARAM(int(clientAt.x), int(clientAt.y));
                touch->keyTouch(window, at, pressed);
            }});
    }
    std::array<bool, 2> playTakesKey{}; // Back, Menu: a press that the screen answers, until it is let go
    std::vector<AndroidKeyEvent> applicationKeyQueue;
    int applicationKeyWait = 0;
    const auto applicationKeyEvents = [&] {
        if (!application) return;
        const auto taken = touch->takeAndroidKeys();
        applicationKeyQueue.insert(applicationKeyQueue.end(), taken.begin(), taken.end());
        // The frame in which the finger lifts closes the caption, so the keys wait for the one after it.
        if (applicationWorld && applicationWorld->playInputClosesCaption()) applicationKeyWait = 3;
        if (applicationKeyWait > 0 && --applicationKeyWait > 0) return;
        // OG-677 review: a release waits for the frame after its press, or a short press would be a touch no frame sees.
        for (bool pressed = false; !applicationKeyQueue.empty() && (applicationKeyQueue.front().down || !pressed);) {
            const auto event = applicationKeyQueue.front();
            applicationKeyQueue.erase(applicationKeyQueue.begin());
            pressed |= event.down;
            // OG-677: a Back press that a button on the screen takes is that button's until it is let go. OG-705: so is a
            // Back or Menu press in a menu that Application::ProcessKeyEvent 0x2d40fd has no answer for: it says No there.
            bool& answered = playTakesKey[event.key == RetailApplicationKeys::keyBack ? 0 : 1];
            if (event.down) {
                const bool menuTakes = menu && menu->keys().takesBack();
                if (menuTakes) menu->keys().back();
                answered = menuTakes || (event.key == RetailApplicationKeys::keyBack && applicationWorld &&
                                         applicationWorld->playInputTakesBack());
            }
            if (answered) continue;
            if (event.down) application->keys().pressed(event.key);
            else {
                application->keys().released(event.key);
                touch->cancelKeyTouch(window);
            }
        }
    };
    // OG-763: while the movie plays, MyVideoView has the input and the native application gets none. True when the skip button
    // was pressed. The Android Back key puts the task into the background, and the player who comes back finds the movie where
    // it was, without the button; Windows has no such background, so Esc and the gamepad's B do what is left of it. Enter,
    // Space and the gamepad's A, which the original did not have, show the button and then press it.
    const auto movieInput = [&] {
        if (!smokeTest) touch->pollGamepad(window);
        const bool shown = movieSkip.shown();
        const bool confirm = touch->takeConfirmPress(), tap = touch->takePress();
        const bool click = touch->takeSkipButtonRelease() > 0;
        bool back = false;
        for (const auto& event : touch->takeAndroidKeys())
            back |= event.key == RetailApplicationKeys::keyBack && !event.down; // onKeyUp
        if (shown && (click || confirm)) return true;
        if (tap || confirm) movieSkip.tap(movieTime);
        if (back) movieSkip.hide();
        const auto [screenWidth, screenHeight] = application->screenDimensions();
        touch->setSkipButtonRegion(movieSkip.region(float(screenWidth), float(screenHeight)));
        if (movieSkip.shown() != shown)
            std::cout << "The intro movie's skip button is " << (shown ? "hidden" : "shown") << " at " << int(movieTime)
                      << " ms.\n" << std::flush;
        return false;
    };
    const auto stepMainMenu = [&](double milliseconds) {
        for (const auto& event : touch->menuPointerEvents())
            menu->pointer(event.x, event.y, event.down, touch->keyTouchDown());
        touch->clearMenuPointerEvents();
        if (!smokeTest) touch->pollGamepad(window);
        feedMenuKeys(*menu, *touch, touch->takeMenuKeys()); // OG-705
        menu->navigate(touch->takeMenuNavigation(), milliseconds);
        menu->advance(milliseconds);
    };
    bool skipSmokeDraws = false; // OG-705: --menu-keys-smoke-test draws some frames only
    const auto updateWorld = [&](double milliseconds) {
        if (!smokeTest) touch->pollGamepad(window);
        applicationKeyEvents();
        applicationClock += milliseconds;
        const auto elapsed = static_cast<int32_t>(applicationClock);
        applicationClock -= elapsed;
        StateBase* const topBefore = retailStateMachineTop(machine); // Application::Update 0x2d515c
        const bool switched = applicationWorld->update(elapsed);
        // OG-478: a quit to the main menu ran inside that update (quitToMainMenu): the world is released now that its
        // update has returned. The top state changed (GSMainMenu), so Application::Update skips _Draw.
        if (retiredWorld) {
            retiredWorld.reset();
            return false;
        }
        if (!switched && retailStateMachineTop(machine) == topBefore && !skipSmokeDraws) drawState(); // 0x2d5168
        return false;
    };
    // OG-488: the long blocks of the update lambda and of the smoke tests below run in named [&] lambdas, called
    // where the blocks were: each has its own Debug stack frame instead of adding its locals to every call chain
    // through this function.
    const auto update = [&](double milliseconds) {
        if (applicationWorld) return updateWorld(milliseconds);
        // OG-479: before the main menu's touches (MenuManager::update reads them)
        if (!moviePlays()) applicationKeyEvents();
        machine.update(milliseconds);
        if (menu) {
            stepMainMenu(milliseconds);
            // OG-398: Widgets::Language::OnEvent 0x2efc31 switches the application StringManager's pack (and saves
            // it with the preferences); the game load reads the language from that pack.
            language = retailLanguagePacks.at(static_cast<size_t>(application->strings().currentPack()));
            if (menu->takeExitRequest()) {
                PostQuitMessage(0);
                return true;
            }
            const bool continueGame = menu->takeContinueRequest();
            if (openingSmokeTest || continueGame || menu->takeNewGameRequest()) {
                // OG-284: Menus::MainMenu::Notify 0x2ea478's load start: MainMenu +0x68 (Continue only), then
                // StateMachine::switchState<GSLoading> 0x2e7479 on the application StateMachine over a
                // production RetailWorldSession; the menu runtime stays the application's MenuManager.
                applicationWorld = std::make_unique<ApplicationWorld>(*application, *assets, *touch, *menu,
                                                                      *applicationHud, gameRandom48,
                                                                      *deviceVirtualTimer, continueGame,
                                                                      // OG-286b: the smokes' simulated device
                                                                      // clock (reproducible session frames); the
                                                                      // application's is the steady_clock.
                                                                      smokeTest || openingSmokeTest ? &smokeClock
                                                                                                    : nullptr);
                applicationWorld->bindQuitToMainMenu(quitToMainMenu); // OG-478: Menus::Map::Update's quit
                touch->clearMenuPointerEvents();
                menu->enterGame();
                applicationWorld->enterLoading();
                std::cout << "Entered GSLoading on the application StateMachine over a RetailWorldSession ("
                          << (continueGame ? "Continue" : "New Game") << ").\n" << std::flush;
                return false;
            }
            nextMenuFrame -= milliseconds;
            if (nextMenuFrame <= 0) {
                drawMainMenu(nullptr);
                nextMenuFrame = splash->frameMs;
            }
            return false;
        }
        if (introFinished) {
            if (!fadeTime) {
                playOnApplication([&](RetailAudio& sound) { sound.update(milliseconds); });
                // OG-763: a finger on the original's 480 x 320, or a key that presses buttons.
                if (!smokeTest) touch->pollGamepad(window);
                bool tapped = touch->takeMenuNavigation().accept;
                for (const auto& event : touch->menuPointerEvents())
                    tapped |= splashTap.pointer(event.x, event.y, event.down, event.motion);
                touch->clearMenuPointerEvents();
                touch->takeMenuKeys();
                if (!tapped) return false;
                touch->stopMenuPointer(); // until the menu is there
                applicationSound->stopLowFpsMusic(); // OG-679: GSSplash::update 0x2e389a
                fadeTime = 0;
                machine._switchState(new StartupFrame([&] {
                    auto& frame = picture.begin(0xff000000u);
                    frame.layer("splash");
                    drawSplash(frame, splash->backgroundLayer, 1, false);
                    if (const auto opacity = splash->opacities.at(shownFadeFrame))
                        drawSplash(frame, splash->outgoingLayer, float(opacity) / 256, true);
                    picture.show(nullptr, nullptr);
                }));
                drawState();
                return false;
            }
            *fadeTime += milliseconds;
            const auto last = splash->opacities.size() - 1;
            const auto frame = std::min(last, size_t(*fadeTime / splash->frameMs));
            if (frame != shownFadeFrame) {
                shownFadeFrame = frame;
                drawState();
            }
            if (frame != last) return false;
            std::cout << "Completed widgetSplash hide timeline and displayed the main-menu background.\n" << std::flush;
            menu = std::make_unique<MenuRuntime>(*assets, splash->exports, application->strings(),
                                                 &*applicationSound);
            // OG-481: launchTwitter's nativeOpenBrowser 0x2d1869 on Windows: the shell's "open" of the URL, only in the
            // interactive application and only from the Infos button 4 click (its Confirm's yes). Smokes bind nothing,
            // so a launchTwitter there throws instead of opening a browser.
            if (!smokeTest)
                menu->bindBrowser([](const char* url) {
                    const std::wstring wide(url, url + std::strlen(url)); // the URL is ASCII
                    const auto result = reinterpret_cast<INT_PTR>(
                        ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
                    if (result <= 32)
                        std::cerr << "launchTwitter: ShellExecuteW could not open " << url << " (" << result << ").\n"
                                  << std::flush;
                });
            application->bindMenu(&menu->menuManager(), &menu->menuHost()); // OG-319: MenuManager::getInstance
            menu->bindPreferences(&application->preferences()); // OG-395: Widgets::Volumes::OnEvent's save tail
            menu->bindPreferenceTarget(&application->preferences()); // OG-479: Controls / Show Tutorials stores
            touch->startMenuPointer();
            drawMainMenu(nullptr);
            std::cout << "Presented the GameSWF menu through Vulkan.\n" << std::flush;
            return false;
        }

        bool skipped = false;
        if (logoFrame) {
            if (!logoFrame->finished()) return false;
            logoFrame = nullptr;
            nextFrame = movie->next();
            if (!nextFrame) throw std::runtime_error("The intro movie has no video frames.");
            movieTime = nextFrame->timestampMs;
            // Application::LogoUpdate 0x2d5898 reads no input: what came during the logo is nobody's.
            touch->takePress();
            touch->takeConfirmPress();
            touch->takeSkipButtonRelease();
            if (!smokeTest) movie->startAudio(automated);
            machine._switchState(new StartupFrame(showMovieFrame));
        } else {
            const auto audio = movie->audioPositionMs();
            movieTime = audio ? std::max(movieTime, *audio) : movieTime + milliseconds;
            skipped = movieInput();
        }

        bool redraw = false;
        while (!skipped && nextFrame && nextFrame->timestampMs <= movieTime) {
            currentFrame = std::move(nextFrame);
            nextFrame = movie->next();
            redraw = true;
        }
        if (redraw) drawState();
        else if (!skipped && movieSkip.shown() != movieSkipDrawn) drawMovieFrame();
        if (skipped) {
            std::cout << "The intro movie was skipped at " << int(movieTime) << " ms.\n";
        } else {
            if (nextFrame && !smokeTest) return false;
            if (!smokeTest && movieTime < movie->durationMs()) return false;
        }
        movie->stopAudio();
        movieSkip.hide();
        touch->setSkipButtonRegion(std::nullopt);
        std::cout << "Presented " << displayedFrames << " intro video frames.\n";
        showSplash();
        if (smokeTest) return true;
        introFinished = true;
        // OG-679: GSSplash::update once the video has ended: the menu's music, until the tap.
        playOnApplication([](RetailAudio& sound) { sound.playLowFpsMusic(RetailAudio::mainMenuMusic, true); });
        touch->startMenuPointer();
        return false;
    };
    // OG-724 (STATE_MACHINE.md "Pause and resume"): the window without the focus, minimised, locked or asleep.
    if (application)
        application->bindPauseOwners(RetailApplicationPauseOwners{
            [&] { applicationSound->stopAll(); },
            [&] { return applicationWorld && applicationWorld->session().loader().gameLoaded(); },
            [&] {
                // The original ignores a file it cannot write.
                try {
                    RetailSaveGame(*assets, applicationWorld->session().saveSource()).sampleAndSave();
                } catch (const std::runtime_error& error) {
                    std::cerr << "The game was not saved: " << error.what() << '\n';
                }
            },
            [&] {
                const auto* mission = applicationWorld->session().host().mission();
                if (!mission)
                    throw std::logic_error("Application::Quit 0x2d4e04: Mission::getState 0x335c99 reads ScriptManager +0x3c, "
                                           "which is NULL.");
                return mission->getState();
            },
            [&]() -> std::optional<std::uint32_t> {
                const auto player = applicationWorld ? applicationWorld->session().player() : nullptr;
                if (!player) return std::nullopt;
                return player->flags240();
            },
            [&] { applicationWorld->session().player()->stop(); },
            [&] { applicationClock = 0; },
            // GSSplash (kind 21) from the movie's end to the menu, GSMainMenu (kind 18) after it.
            [&] { return (introFinished || menu) && !applicationWorld; },
            [&] {
                playOnApplication([](RetailAudio& sound) { sound.playLowFpsMusic(RetailAudio::mainMenuMusic, true); });
            }});
    // While MyVideoView plays intro.mp4 only the movie stops, and goes on where it was, without its skip button (OG-763).
    const auto pauseApplication = [&] {
        if (moviePlays()) {
            movie->pauseAudio();
            movieSkip.hide();
            touch->setSkipButtonRegion(std::nullopt);
        } else if (application) application->pause();
    };
    const auto resumeApplication = [&] {
        if (touch) {
            touch->applicationResumed(window);
            // The Android keys: a press from before the return is lost, and with it its own release. The release of a key
            // that the application has seen going down stays.
            const auto taken = touch->takeAndroidKeys();
            applicationKeyQueue.insert(applicationKeyQueue.end(), taken.begin(), taken.end());
            std::vector<AndroidKeyEvent> kept;
            std::array<bool, 2> lost{};
            for (const auto& event : applicationKeyQueue) {
                bool& gone = lost[event.key == RetailApplicationKeys::keyBack ? 0 : 1];
                if (event.down) gone = true;
                else if (!std::exchange(gone, false)) kept.push_back(event);
            }
            applicationKeyQueue = std::move(kept);
        }
        if (moviePlays()) movie->resumeAudio();
        else if (application) application->resume();
    };
    // OG-739: the player closes the window. Android pauses the activity before it ends it, so Application::Pause comes first
    // and saves in Mission state 4 too, where Application::Quit alone does not.
    const auto closeApplication = [&] {
        if (!application) return;
        application->pause();
        application->saveOnQuit();
    };
    // OG-750: the same when Windows ends the session, in time: the process may not live on to the end of the message loop.
    struct SessionEnd {
        WindowPause* pause;
        ~SessionEnd() { if (pause) pause->onSessionEnd(nullptr); } // it borrows closeApplication
    } sessionEnd{windowPause};
    if (windowPause) windowPause->onSessionEnd(closeApplication);
    auto lastTick = std::chrono::steady_clock::now();
    bool unseen = false; // OG-648: the window has lost its picture
    std::chrono::steady_clock::duration dispatched{}; // in message handlers: moving the window keeps one busy till it ends
    const auto lookUnseen = [&] {
        RECT client{};
        unseen |= vk.loss != VulkanRecovery::none || vk.suboptimal || IsIconic(window) ||
                  (GetClientRect(window, &client) && (uint32_t(client.right) != info.imageExtent.width ||
                                                      uint32_t(client.bottom) != info.imageExtent.height));
    };
    // The frame that is not run: its time is no time of the game.
    const auto standStill = [&] {
        lastTick = std::chrono::steady_clock::now();
        vk.waited = dispatched = {};
    };
    // OG-724: true when the application is paused and this frame is not run. Application::Pause runs at once, whatever the
    // display device does; Application::Resume waits for the device, and its frame has no Application::Update (appRun
    // 0x2d269d). The device's 30 seconds (recoverVulkan) do not run while the player is away.
    const auto pausedTick = [&] {
        if (!windowPause) return false;
        if (windowPause->takePause()) pauseApplication();
        if (!windowPause->paused()) return false;
        if (!windowPause->wantsResume()) {
            vk.lostSince.reset();
        } else {
            lookUnseen();
            if (!IsIconic(window) && recoverVulkan(vk)) {
                windowPause->resumed();
                resumeApplication();
            }
        }
        standStill();
        return true;
    };
    if (smokeTest) {
        if (logo)
            runSessionSmokes(smokes, {window, vk, picture, smokeClock, machine, assets, splash, touch, movie, windowPause,
                                      application, applicationHud, applicationSound, menu, applicationWorld, retiredWorld,
                                      sessionFrame, sessionFrameResult, logoDuration, applicationClock, introFinished,
                                      skipSmokeDraws, lastTick, dispatched, drawState, drawMainMenu, quitApplication,
                                      closeApplication, applicationKeyEvents, stepMainMenu, updateWorld, update, moviePlays,
                                      pausedTick, movieSkip});
        return;
    }

    constexpr UINT_PTR startupTimer = 1;
    lastTick = std::chrono::steady_clock::now();
    if (!SetTimer(window, startupTimer, 16, nullptr))
        throw std::runtime_error("Could not start the Win32 startup timer.");
    MSG message{};
    BOOL result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (message.hwnd == window && message.message == WM_TIMER && message.wParam == startupTimer) {
            if (pausedTick()) continue; // OG-724
            // OG-648 (VULKAN_RECOVERY.md): a minimised window has nothing to draw on. The game stands still, as the
            // original's does without its surface, and this timer looks for the window 60 times a second.
            lookUnseen();
            if (IsIconic(window) || !recoverVulkan(vk)) {
                standStill();
                continue;
            }
            // The time that a lost device or a moved window took is no time of the game.
            const auto now = std::chrono::steady_clock::now();
            const auto paused = std::exchange(vk.waited, {}) + std::exchange(dispatched, {});
            const std::chrono::duration<double, std::milli> elapsed = now - std::min(lastTick + paused, now);
            lastTick = now;
            const auto frame = vk.frame;
            try {
                if (logo && update(elapsed.count())) KillTimer(window, startupTimer);
                // The logo and the splash are drawn once: their picture again. The menu and the game draw all the time.
                if (std::exchange(unseen, false) && !menu && !applicationWorld && vk.frame == frame)
                    drawState();
            } catch (const WindowClosed&) {
                break;
            }
            continue;
        }
        TranslateMessage(&message);
        const auto handled = std::chrono::steady_clock::now();
        DispatchMessageW(&message);
        dispatched += std::chrono::steady_clock::now() - handled;
    }
    if (result < 0) throw std::runtime_error("Could not read the Win32 message queue.");
    closeApplication(); // OG-739
    quitApplication();
}
}

void presentImage(HWND window, const Image& image, bool smokeTest)
try {
    presentImages(window, nullptr, nullptr, image, smokeTest);
} catch (const WindowClosed&) { // before its message loop
}

void presentStartup(HWND window, const StartupLogo& logo, IntroMovie& movie, const SplashFrames& splash,
                    Win32TouchInput& touch, ResourceFileSystem& assets, bool smokeTest, RetailLanguage language,
                    const SessionSmokeOptions& smokes, WindowPause* windowPause)
try {
    presentImages(window, &logo, &movie, splash.show, smokeTest, &splash, &touch, &assets, language, smokes, windowPause);
} catch (const WindowClosed&) { // before its message loop
}
