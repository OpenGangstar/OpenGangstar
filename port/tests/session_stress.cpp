// OG-765: the whole world session under orders that a player and the traffic produce in any sequence: cars that explode in
// a crowd, people who die or are taken away while others hold them, spawn limits, the wanted level, missions that begin,
// fail and end, menus, and the end of the session at any moment with a new load after it.
//
// The world is the application's own (ApplicationWorld over a RetailApplication, without a window, a graphics device or a
// sound device), and a frame is Application::Update and _Draw as startup_loop.cpp runs them, with the 2D and 3D records
// discarded. All that happens follows from the seed. An exception anywhere ends the run and prints the last events.
//
// Input goes through the application's own events (touches, keys, the pause of a lost focus). Four events are short cuts to a
// state that play brings about by itself: damage (applyDamage), the wanted level, a script's move of an object (moveObject,
// opcode 24), and the rental of a car from the menu. After each frame the references that outlive a frame are checked: a target,
// driver, lock, map entry, camera target, closest shop or body that names an object which is gone ends the run.
//
// Without seeds it first runs the two cases that long runs found (an officer's weapon that is destroyed while the list of the
// visible nodes names it; a burning car with the Player in it, far from the picture), then a short run of two seeds.
//
// session_stress_test --assets <folder> [<first seed> <last seed> <frames>]
#include "../application_input.h"
#include "../application_world.h"
#include "../menu_navigation.h"
#include "../menu_swf.h"
#include "../retail_jump_surface.h"
#include "../retail_level_object_kinds.h"
#include "../retail_npc.h"
#include "../retail_rocket_object.h"
#include "../retail_save.h"
#include "../retail_spawn_point.h"
#include "../retail_state_machine.h"
#include "../retail_vehicle.h"
#include "../session_ui_draws.h"
#include "../world_host_gs3d.h"
#include "../world_host_script_flow.h"
#include "IFileStream.h"
#include "session_test_support.h"
#include "wave_output_fake.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>

namespace {
struct SilentMedia final : RetailMediaBackend {
    void playBig(unsigned, float, bool) override {}
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override {}
    void stopAll() override {}
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};

std::map<std::uint16_t, std::string> menuExports(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> stream(files.openResource("newmenu.swf"));
    if (!stream)
        throw std::runtime_error("newmenu.swf");
    return readSwfSplash(*stream).exports;
}

RetailAudio soundManager(ResourceFileSystem &files, session_test::SteppedClock &clock, bool sounds) {
    if (sounds)
        return RetailAudio(files, &clock);
    return RetailAudio(readRetailSoundIndex(files), std::make_unique<SilentMedia>());
}

// The application that outlives every world, as presentImages builds it.
struct Program {
    session_test::SteppedClock clock;
    ResourceFileSystem files;
    Win32TouchInput touch{retailProcessDeviceScreen()};
    RetailVirtualTimer virtualTimer{clock};
    RetailApplication application;
    ApplicationHud hud{files};
    RetailAudio audio;
    RetailRandom48 random;
    MenuRuntime menu;
    std::unique_ptr<ApplicationWorld> world, retired;
    int ends = 0;
    const bool sounds; // the game's own sound output over the devices of wave_output_fake.h

    Program(const std::filesystem::path &assets, const std::filesystem::path &saves, std::uint32_t seed, bool sounds)
        : files(assets, saves),
          application(RetailApplicationOwners{files, touch, RetailLanguage::english,
                                              {touch.getRightBound() + 1, touch.getBottomBound() + 1}}),
          audio(soundManager(files, clock, sounds)),
          menu(files, menuExports(files), application.strings(), &audio), sounds(sounds) {
        application.bindHud(&hud.hud);
        application.bindSoundManager(&audio);
        application.bindMenu(&menu.menuManager(), &menu.menuHost());
        menu.bindPreferences(&application.preferences());
        menu.bindPreferenceTarget(&application.preferences());
        menu.bindBrowser([](const char *) {});
        clock.now = seed;
        retailApplicationSeedRandom48(random, clock);
        clock.now = 0;
        touch.startMenuPointer();
        touch.startAndroidKeys();
        application.bindKeyOwners(RetailApplicationKeyOwners{
            [this] { return !world; }, [this] { return world && world->inCutscene(); },
            [this](std::int16_t x, std::int16_t y, bool pressed) {
                const Point2D<short> point{x, y};
                if (pressed)
                    touch.touchBegan(point, 2);
                else
                    touch.touchEnded(point, 2);
            }});
        application.bindPauseOwners(RetailApplicationPauseOwners{
            [this] { audio.stopAll(); }, [this] { return world && world->session().loader().gameLoaded(); },
            [this] { (void)RetailSaveGame(files, world->session().saveSource()).sampleAndSave(); },
            [this] { return world->session().host().mission()->getState(); },
            [this]() -> std::optional<std::uint32_t> {
                const auto player = world ? world->session().player() : nullptr;
                return player ? std::optional(player->flags240()) : std::nullopt;
            },
            [this] { world->session().player()->stop(); }, [] {}, [this] { return !world; }, [] {}});
    }
    ~Program() {
        // Application::Quit 0x2d4cd0, as presentImages' quitApplication.
        if (world)
            world->quit();
        application.bindMenu(nullptr, nullptr);
        application.bindSoundManager(nullptr);
        menu.bindPreferences(nullptr);
        menu.bindPreferenceTarget(nullptr);
        retired.reset();
        world.reset();
        application.bindHud(nullptr);
    }
    void start(bool continueGame) {
        world = std::make_unique<ApplicationWorld>(application, files, touch, menu, hud, random, virtualTimer, continueGame,
                                                   &clock);
        world->bindQuitToMainMenu([this] { toMainMenu(); });
        touch.clearMenuPointerEvents();
        menu.enterGame();
        world->enterLoading();
    }
    void toMainMenu() {
        world->quitToMainMenu();
        retired = std::move(world);
        application.touchScreen().clear();
        touch.clearMenuPointerEvents();
        menu.enterMainMenu();
        touch.startMenuPointer();
        ++ends;
    }
    RetailWorldSession &session() { return world->session(); }
    void tick() {
        clock.now += 33;
        if (!sounds)
            return;
        output::time += 33;
        output::play(output::rate * 33 / 1000);
        const std::lock_guard<std::recursive_mutex> lock(output::mutex);
        for (auto &device : output::devices) { // nobody looks at what they played
            device->samples.clear();
            device->written.clear();
        }
        output::mix.clear();
    }
    // applicationKeyEvents of startup_loop.cpp: who takes Back and Menu.
    void androidKeys() {
        const auto taken = touch.takeAndroidKeys();
        keyQueue.insert(keyQueue.end(), taken.begin(), taken.end());
        if (world && world->playInputClosesCaption())
            keyWait = 3;
        if (keyWait > 0 && --keyWait > 0)
            return;
        for (bool pressed = false; !keyQueue.empty() && (keyQueue.front().down || !pressed);) {
            const auto event = keyQueue.front();
            keyQueue.erase(keyQueue.begin());
            pressed |= event.down;
            bool &answered = playTakesKey[event.key == RetailApplicationKeys::keyBack ? 0 : 1];
            if (event.down) {
                const bool menuTakes = menu.keys().takesBack();
                if (menuTakes)
                    menu.keys().back();
                answered = menuTakes || (event.key == RetailApplicationKeys::keyBack && world && world->playInputTakesBack());
            }
            if (answered)
                continue;
            if (event.down)
                application.keys().pressed(event.key);
            else
                application.keys().released(event.key);
        }
    }
    // One frame of the main menu, as startup_loop.cpp's stepMainMenu and drawMainMenu.
    void mainMenuFrame() {
        tick();
        androidKeys();
        touch.clearMenuPointerEvents();
        feedMenuKeys(menu, touch, touch.takeMenuKeys());
        menu.navigate(touch.takeMenuNavigation(), 33);
        menu.advance(33);
        SessionUiDraws picture;
        const auto size = application.screenDimensions();
        picture.begin(std::uint32_t(size[0]), std::uint32_t(size[1]), 0xff000000u);
        menu.record(picture);
    }
    std::array<bool, 2> playTakesKey{};
    std::vector<AndroidKeyEvent> keyQueue;
    int keyWait = 0;
    // False once the world has ended in this frame.
    bool frame(bool draw) {
        tick();
        androidKeys();
        auto *before = retailStateMachineTop(application.stateMachine());
        const bool switched = world->update(33);
        if (retired) {
            retired.reset();
            return false;
        }
        if (switched || retailStateMachineTop(application.stateMachine()) != before || !application.stateMachine().isDrawable())
            return true;
        auto &boundary = session().boundary();
        boundary.updateScene(-123456.0f, false, session().virtualTimer());
        if (application.drawAll())
            boundary.sceneManager().drawAll(boundary.sceneDrawAllHost());
        (void)boundary.takeDriverCalls();
        (void)boundary.takeBatchDraws();
        (void)boundary.takeMeshDraws();
        (void)boundary.takeVertexDraws();
        application.stateMachine().draw();
        if (draw) {
            SessionUiDraws picture;
            const auto size = application.screenDimensions();
            picture.begin(std::uint32_t(size[0]), std::uint32_t(size[1]), 0xff000000u);
            world->drawOverlays(picture);
        }
        return true;
    }
};

constexpr int kindGameplay = 1, kindInGameMenu = 16;

class Stress {
  public:
    Stress(const std::filesystem::path &assets, const std::filesystem::path &saves, std::uint32_t seed)
        : assets(assets), saves(saves), random(seed * 2654435761u + 1), missions(seed % 3 == 0 ? 1 : 4), sounds(seed % 4 == 0) {
        restart();
    }

    void run(int frames) {
        load(false);
        staticBodies();
        for (at = 0; at < frames; ++at) {
            if (saveHolder && --holdSave <= 0)
                letSaveGo();
            if (sounds && output::fails[output::callWrite] && roll(60) == 0) {
                note("the sound output is back");
                output::plug();
            }
            if (!p->world) {
                mainMenu();
                continue;
            }
            if (playable()) {
                away = 0;
                patience = 60 + (roll(3) ? 0 : roll(600));
                ++counts["frames in play"];
                if (seated())
                    ++counts["frames in a car"];
                if (auto *body = player().characterPhysics() ? player().characterPhysics()->actor().body() : nullptr)
                    proxies = std::max(proxies, int(body->GetWorld()->GetProxyCount()));
                if (roll(12) == 0)
                    event();
                if (p->world)
                    keys();
                fingers();
            } else if (++away > patience && away % 20 == 0) {
                leaveMenu();
            } else if (menuOnTop() && roll(12) == 0) {
                menuTouch();
            }
            if (p->world)
                step();
        }
    }
    // OG-765: the pause menu is on top while the world is still drawn from the last list of GS3DStuff::updateVisibility, and
    // a police officer whose gun is in that list gets another one. The original calls a function of the freed scene node;
    // the port leaves the node out of the picture and says so once.
    bool weaponLeavesTheList() {
        std::ostringstream log;
        auto *const before = std::cerr.rdbuf(log.rdbuf());
        const auto lines = [&] {
            std::size_t n = 0;
            const std::string all = log.str(), line = "Deviation (reported once): CCustomSceneManager::OnRegisterSceneNode 0x2d7a8a";
            for (auto at = all.find(line); at != std::string::npos; at = all.find(line, at + 1))
                ++n;
            return n;
        };
        try {
            RetailWorldSessionAiParts parts([this] { return &s(); });
            load(false);
            for (at = 0; at < 6000 && lines() == 0; ++at) {
                if (!playable()) {
                    if (at % 20 == 0)
                        leaveMenu();
                    if (!p->world)
                        load(false);
                    p->frame(true);
                    continue;
                }
                player().setHealth(player().getMaxHealth());
                if (at % 300 == 0) {
                    farAway();
                    rows().setWantedLevel(5);
                    rows().processWantedLevel();
                }
                p->frame(true);
                const auto armed = [&] {
                    std::vector<RetailNpc *> out;
                    for (auto *npc : around<RetailNpc>(5000.f, true))
                        if (!npc->isDead() && npc->getWeapon() && npc->weaponTypeValue().value_or(0) != 0 && npc->sceneNode())
                            out.push_back(npc);
                    return out;
                };
                if (at % 40 != 0 || !playable() || armed().empty())
                    continue;
                key(VK_APPS, true);
                for (int i = 0; i < 40 && p->world && playable(); ++i) {
                    if (i == 2)
                        key(VK_APPS, false);
                    p->frame(true);
                }
                key(VK_APPS, false);
                if (!p->world || !top(kindInGameMenu))
                    continue;
                for (auto *npc : armed())
                    retailNpcEquipWeapon(parts.combat(*npc), false, false);
                p->frame(true);
                p->frame(true);
            }
        } catch (...) {
            std::cerr.rdbuf(before);
            throw;
        }
        std::cerr.rdbuf(before);
        return lines() == 1;
    }
    // The Player sits in a car that burns, and a script brings the car to another part of the city (CarDriveTo and MoveTo
    // do, ScriptManager::moveObject 0x33f0f9). In that frame the camera is still at the old place, so the car is far from the
    // picture. Seed 5078 found it. The original gave the car back with the Player in it.
    bool burningCarStays() {
        std::ostringstream log;
        auto *const before = std::cerr.rdbuf(log.rdbuf());
        const auto stayed = [&] {
            return log.str().find("Deviation (reported once): GS3DStuff::checkForDespawn 0x2dd1b0") != std::string::npos;
        };
        try {
            load(false);
            for (at = 0; at < 3000 && !stayed(); ++at) {
                if (!playable()) {
                    if (at % 20 == 0)
                        leaveMenu();
                    if (!p->world)
                        load(false);
                } else if (!seated()) {
                    player().setHealth(player().getMaxHealth());
                    if (at % 30 == 0) // MoveTo "Player" <car> seats him
                        for (auto *car : around<RetailVehicle>(20000.f, true))
                            if (!car->name() && !car->isDead() && car->body()) {
                                rows().moveObject(rows().player(), RetailWorldScriptGame::handle(car));
                                break;
                            }
                } else if (at % 5 == 0) {
                    auto &own = s().npcVehicles().vehicle(*player().getVehicle());
                    if (!own.isDead())
                        own.applyDamage(100000);
                    const auto from = own.getPosition();
                    for (int list = 0; list < 3; ++list)
                        for (auto *e = lists().first(list); e; e = e->next())
                            if (auto *place = dynamic_cast<RetailTransformation *>(e); place && place->name()) {
                                const auto to = place->getPosition();
                                if (std::hypot(to[0] - from[0], to[1] - from[1]) < 20000.f)
                                    continue;
                                rows().moveObject(RetailWorldScriptGame::handle(&own), RetailWorldScriptGame::handle(place));
                                list = 3;
                                break;
                            }
                }
                p->frame(true);
                everyReferenceHasItsObject();
            }
            for (int i = 0; i < 300 && p->world; ++i) // it explodes, the Player dies and comes back
                p->frame(true);
        } catch (...) {
            std::cerr.rdbuf(before);
            throw;
        }
        std::cerr.rdbuf(before);
        return stayed();
    }
    std::string report() const {
        std::string out = "frame " + std::to_string(at) + "; the last events:\n";
        for (const auto &line : history)
            out += "  " + line + '\n';
        return out;
    }
    std::map<std::string, int> counts;
    int proxies = 0; // the most broad-phase proxies at once; the pool holds b2_maxProxies

  private:
    const std::filesystem::path assets, saves;
    std::unique_ptr<Program> p;
    std::minstd_rand random;
    std::deque<std::string> history;
    int at = 0, away = 0, patience = 60;
    HANDLE saveHolder = nullptr; // another program that has the saved game open
    int holdSave = 0;
    const int missions; // one of so many mission events happens
    const bool sounds;  // the sound output is there, and goes away sometimes
    const bool trace = GetEnvironmentVariableA("OPENGANGSTAR_STRESS_TRACE", nullptr, 0) != 0;
    std::array<bool, 256> down{};
    std::optional<Point2D<short>> finger;

  public:
    ~Stress() {
        letSaveGo();
        output::plug();
    }

  private:
    int roll(int n) { return int(random() % std::uint32_t(n)); }
    void note(const std::string &what, const std::string &detail = {}) {
        ++counts[what];
        history.push_back(std::to_string(at) + ": " + what + (detail.empty() ? "" : " " + detail));
        if (trace)
            std::cerr << history.back() << '\n' << std::flush;
        if (history.size() > 25)
            history.pop_front();
    }
    RetailWorldSession &s() { return p->session(); }
    RetailScriptHost &rows() { return s().scriptHost(); }
    RetailPlayerObject &player() { return *s().player(); }
    RetailGameObjectManagerLists &lists() { return s().loader().manager()->lists(); }
    bool seated() { return (player().flags240() & 0x400u) != 0; }
    bool top(int kind) {
        auto *state = retailStateMachineTop(p->application.stateMachine());
        return state && state->isKindOf(kind);
    }
    // The pause menu with its map: the HUD is hidden and the quit button on the screen.
    bool mapOpen() {
        auto &menu = p->menu.menuHost();
        return top(kindInGameMenu) && menu.depth() > 0 && menu.currentStateName() == "Map";
    }
    bool playable() {
        if (!p->world || !s().loader().gameLoaded() || !s().player())
            return false;
        // Before the first script of a new game has placed the player, there is no ground below him and no weapon in his hand.
        auto *physics = player().characterPhysics();
        if (!physics || !physics->actor().heightController().state(0).hasHeightmap)
            return false;
        return top(kindGameplay) && p->hud.hud.isVisible() && !p->hud.hud.isLocked() &&
               !s().host().controlManager().isLocked() && !s().host().inCinematic();
    }
    void step() {
        p->frame(at % 4 == 0);
        if (at % 8 == 0 && p->world && s().loader().gameLoaded() && s().player())
            everyBodyHasItsObject(), everyReferenceHasItsObject();
    }
    // Who is named by others: an object that is gone, or that went back to its pool and has no scene, is counted here. No
    // reader may stop on it.
    void everyReferenceHasItsObject() {
        std::set<const RetailLevelObject *> known{&player()};
        std::vector<RetailLevelObject *> all{&player()};
        for (int list = 0; list < 3; ++list)
            for (auto *e = lists().first(list); e; e = e->next())
                if (auto *object = dynamic_cast<RetailLevelObject *>(e))
                    known.insert(object), all.push_back(object);
        if (auto *spawn = s().spawnPoints())
            for (auto *object : spawn->spawnPool())
                known.insert(object);
        const auto check = [&](const std::string &who, const RetailLevelObject *object) {
            if (!object)
                return;
            if (!known.count(object))
                throw std::runtime_error(who + " names an object in no list.");
            else if (!object->sceneNode() && !dynamic_cast<const RetailTransformation *>(object)) // that one has a place of its own
                throw std::runtime_error(who + " names an object without a scene.");
        };
        for (auto *object : all) {
            const std::string kind = std::to_string(object->levelCategory());
            if (auto *character = dynamic_cast<RetailCharacter *>(object); character && object->sceneNode()) {
                check("the target of kind " + kind, dynamic_cast<RetailLevelObject *>(character->target().entity().get()));
                if (auto *npc = dynamic_cast<RetailNpc *>(object)) {
                    const auto &words = npc->loadedWords(); // NPC::attackTarget 0x2ff5d0 divides by their difference
                    if (words.unknown404 && words.unknown408 && *words.unknown404 == *words.unknown408)
                        throw std::runtime_error("An NPC without a span between two attacks.");
                    check("+316 of an NPC", npc->rememberedTargetValue());
                    check("+312 of an NPC", npc->targetingCharacterValue());
                }
            }
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(object); vehicle && object->sceneNode()) {
                check("the target of a car", vehicle->aiTarget());
                check("the driver of a car", vehicle->driverObject());
            }
        }
        // RetailVehicleCamera::update reads the car in each frame; the other cameras follow the Player.
        if (const auto &camera = p->world->cameraManager(); camera.mode == 2 && camera.target > retailPlayerCameraObject)
            check("the camera", s().camera().object(camera.target).get());
        if (auto *shop = player().closestShop)
            (void)shop->radius(); // throws for a Shop that is gone
        if (!s().host().mission())
            throw std::runtime_error("The session has no Mission (ScriptManager::getAvailableMissionScripts reads it).");
        check("the lock", s().lock().getInstance().target());
        for (const auto &entry : p->hud.hud.minimap().tracked)
            check("the minimap", reinterpret_cast<const RetailLevelObject *>(std::uintptr_t(entry.object)));
    }
    // What ContactListener and Explosion rely on (RetailWorldContactHost::resolve, RetailWorldExplosion::resolveOwner):
    // the owner of a body is the player or an object that the lists or the spawn pool hold.
    void everyBodyHasItsObject() {
        auto *physics = player().characterPhysics();
        if (!physics || !physics->actor().body())
            return;
        std::set<const RetailPhysicsOwnerState *> known{&physics->actor().ownerState()};
        const auto add = [&](RetailLevelObject *object) {
            if (auto *npc = dynamic_cast<RetailNpc *>(object); npc && npc->characterPhysics())
                known.insert(&npc->characterPhysics()->actor().ownerState());
            else if (auto *vehicle = dynamic_cast<RetailVehicle *>(object))
                known.insert(&vehicle->ownerIdentity());
            else if (auto *rocket = dynamic_cast<RetailRocketObject *>(object); rocket && rocket->rocket().body())
                if (const auto *data = static_cast<const RetailPhysicsBodyData *>(rocket->rocket().body()->GetUserData()))
                    known.insert(data->owner);
        };
        for (int list = 0; list < 3; ++list)
            for (auto *e = lists().first(list); e; e = e->next())
                add(dynamic_cast<RetailLevelObject *>(e));
        if (auto *spawn = s().spawnPoints())
            for (auto *object : spawn->spawnPool())
                add(object);
        for (auto *body = physics->actor().body()->GetWorld()->GetBodyList(); body; body = body->GetNext())
            if (const auto *data = static_cast<const RetailPhysicsBodyData *>(body->GetUserData())) {
                if (data->owner && !known.count(data->owner))
                    throw std::runtime_error("A body's owner is in no list and not in the spawn pool.");
                if (!data->owner && (data->liveNode || data->nodeBounds)) // LevelObject::CastRay 0x3179d5
                    throw std::runtime_error("A body has a node and no owner.");
            } else if (body->GetShapeList()) { // LevelObject::canSeeLevelObject 0x317381 and CastRay
                throw std::runtime_error("A body has a shape and no PhysicsBodyData.");
            }
    }
    void load(bool continueGame) {
        note(continueGame ? "continue" : "new game");
        down = {};
        finger.reset();
        menuFrames = 0;
        p->start(continueGame);
        // Sometimes the player closes the game while it loads.
        const int close = roll(12) == 0 ? roll(20) : -1;
        for (int i = 0; !s().loader().gameLoaded(); ++i) {
            if (i == close) {
                note("the program ends while it loads");
                restart();
                p->start(continueGame);
            }
            if (i > 400)
                throw std::runtime_error("The load does not end.");
            step();
        }
    }
    template <class T> std::vector<T *> around(float radius, bool living) {
        std::vector<T *> out;
        const auto here = player().getPosition();
        for (int list = 0; list < 3; ++list)
            for (auto *e = lists().first(list); e; e = e->next())
                if (auto *object = dynamic_cast<T *>(e)) {
                    if (!object->sceneNode())
                        continue;
                    const auto q = object->getPosition();
                    if (object->enabled() && (!living || !object->isDead()) &&
                        std::hypot(q[0] - here[0], q[1] - here[1]) < radius)
                        out.push_back(object);
                }
        return out;
    }
    void key(int code, bool press) {
        if (down[std::size_t(code)] == press)
            return;
        down[std::size_t(code)] = press;
        p->touch.message(nullptr, press ? WM_KEYDOWN : WM_KEYUP, WPARAM(code), 0);
    }
    void keys() {
        static constexpr std::array<int, 14> codes{'W', 'W', 'A', 'D', 'S', 'F', 'F', 'Q', 'E', 'R', VK_TAB, VK_SPACE, 'X', VK_LEFT};
        if (roll(4) == 0) {
            const int code = codes[std::size_t(roll(int(codes.size())))];
            key(code, !down[std::size_t(code)]);
        }
        if (roll(600) == 0) {
            const int code = roll(2) ? VK_ESCAPE : VK_APPS;
            key(code, true);
            step();
            if (p->world)
                key(code, false);
            note("pause");
        }
    }
    // Fingers on the buttons of the HUD and anywhere else.
    void fingers() {
        if (finger) {
            if (roll(6) == 0) {
                p->touch.touchEnded(*finger, 3);
                finger.reset();
            } else if (roll(3) == 0) {
                const auto size = p->application.screenDimensions();
                finger->x = short(std::clamp(int(finger->x) + roll(61) - 30, 0, int(size[0]) - 1));
                finger->y = short(std::clamp(int(finger->y) + roll(61) - 30, 0, int(size[1]) - 1));
                p->touch.touchMoved(*finger, 3);
            }
            return;
        }
        if (roll(20) != 0)
            return;
        const auto size = p->application.screenDimensions();
        Point2D<short> at{short(roll(int(size[0]))), short(roll(int(size[1])))};
        const auto slot = retailHudResetElements[std::size_t(roll(int(std::size(retailHudResetElements))))];
        if (const auto *element = p->hud.hud.component(slot); element && p->hud.hud.componentVisible(slot))
            at = {short((element->touchRegion[0] + element->touchRegion[2]) / 2),
                  short((element->touchRegion[1] + element->touchRegion[3]) / 2)};
        finger = at;
        p->touch.touchBegan(at, 3);
    }
    void farAway() {
        std::vector<RetailLevelObject *> places;
        for (int list = 0; list < 3; ++list)
            for (auto *e = lists().first(list); e; e = e->next())
                if (auto *o = dynamic_cast<RetailLevelObject *>(e);
                    o && o->name() && (dynamic_cast<RetailNpc *>(o) || dynamic_cast<RetailVehicle *>(o)) && o->sceneNode())
                    places.push_back(o);
        if (places.empty())
            return;
        auto *place = places[std::size_t(roll(int(places.size())))];
        auto *own = seated() ? &s().npcVehicles().vehicle(*player().getVehicle()) : nullptr;
        if (own && roll(3) == 0)
            own->applyDamage(100000);
        note(own && own->isDead() ? "in a burning car to" : "to", place->name());
        auto *car = seated() ? rows().vehicle(rows().player()) ? player().getVehicle().get() : nullptr : nullptr;
        rows().moveObject(car ? RetailWorldScriptGame::handle(&s().npcVehicles().vehicle(*car)) : rows().player(),
                          RetailWorldScriptGame::handle(place));
    }
    bool menuOnTop() { return p->menu.menuHost().depth() > 0; }
    std::optional<MenuKeyNavigation::Button> anyButton() {
        auto buttons = p->menu.keys().buttons(roll(8) == 0);
        if (buttons.empty())
            return std::nullopt;
        return buttons[std::size_t(roll(int(buttons.size())))];
    }
    // Any button that a finger can reach now, in any menu of the game: options, language, shops, map, mission starts, quit.
    void menuTouch() {
        const auto button = anyButton();
        if (!button)
            return;
        if (finger)
            p->touch.touchEnded(*std::exchange(finger, std::nullopt), 3);
        note("menu " + p->menu.menuHost().currentStateName() + " " + button->name());
        Point2D<short> point{button->x, button->y};
        p->touch.touchBegan(point, 1);
        const int frames = 1 + roll(4);
        for (int i = 0; i < frames && p->world; ++i) {
            step();
            if (p->world && roll(4) == 0) {
                point.x = short(std::clamp(point.x + roll(81) - 40, 0, int(p->touch.getRightBound())));
                point.y = short(std::clamp(point.y + roll(81) - 40, 0, int(p->touch.getBottomBound())));
                p->touch.touchMoved(point, 1);
            }
        }
        if (p->world)
            p->touch.touchEnded(point, 1);
    }
    // The main menu, by its buttons, until Continue or New Game.
    void mainMenu() {
        if (++menuFrames > 400) {
            load(roll(3) != 0);
            return;
        }
        if (roll(8) == 0)
            if (const auto button = anyButton()) {
                note("main menu " + p->menu.menuHost().currentStateName() + " " + button->name());
                p->menu.pointer(button->x, button->y, true);
                p->mainMenuFrame();
                p->menu.pointer(button->x, button->y, false);
            }
        p->mainMenuFrame();
        if (p->menu.takeExitRequest()) {
            note("the main menu's exit");
            restart();
        } else if (p->menu.takeContinueRequest()) {
            load(true);
        } else if (p->menu.takeNewGameRequest()) {
            load(false);
        }
    }
    // Another program has the saved game open: no save reaches the disk until it lets go.
    void holdTheSave() {
        if (saveHolder)
            return;
        const auto handle = CreateFileW((saves / "Gangstar2.sav").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return;
        saveHolder = handle;
        holdSave = 1 + roll(400);
        note("the saved game is held");
    }
    void letSaveGo() {
        if (saveHolder)
            CloseHandle(std::exchange(saveHolder, nullptr));
    }
    void shop() {
        const auto shops = around<RetailShopObject>(1e9f, false);
        if (shops.empty() || seated())
            return;
        auto *shop = shops[std::size_t(roll(int(shops.size())))];
        note("to a shop", std::to_string(shop->metatype()));
        player().setPosition(shop->getPosition());
        key('E', false);
        for (int i = 0; i < 4 && p->world; ++i)
            step();
        if (p->world)
            key('E', true);
    }
    // A menu, a caption or a failure: one of the buttons that leave it.
    void leaveMenu() {
        if (!p->world)
            return;
        for (int code = 0; code < 256; ++code)
            key(code, false);
        if (finger)
            p->touch.touchEnded(*std::exchange(finger, std::nullopt), 3);
        const bool quit = roll(5) == 0;
        for (const char *button : {quit ? "btnYes" : "btnNo", "btnNo", "btnClose", "btnBack", "btnOk"})
            if (const auto centre = p->menu.centreOf(button); centre && centre->first >= 0 && centre->second >= 0) {
                note("touch", button);
                const Point2D<short> point{short(centre->first), short(centre->second)};
                p->touch.touchBegan(point, 1);
                step();
                step();
                if (!p->world)
                    return;
                p->touch.touchEnded(point, 1);
                return;
            }
        const int code = roll(2) ? VK_RETURN : VK_ESCAPE;
        key(code, true);
        step();
        step();
        if (p->world)
            key(code, false);
    }
    // OG-765: the game's data alone, in no place of the city, fills the broad phase or lies outside the world
    // (RetailGs3dCollisionBodies::create).
    void staticBodies() {
        const auto &bodies = *s().collisionBodies();
        struct Group {
            b2Vec2 from{4000.f, 4000.f}, to{-4000.f, -4000.f};
            int bodies = 0;
        };
        std::vector<Group> groups(bodies.size());
        for (std::int32_t i = 0; i < std::int32_t(bodies.size()); ++i)
            for (std::size_t k = 0; k < bodies.definitions(i); ++k) {
                const auto &d = bodies.definition(i, k);
                float reach = 0.f;
                for (std::int32_t v = 0; v < d.polygon.vertexCount; ++v)
                    reach = std::max(reach, d.polygon.vertices[v].Length());
                const auto at = d.body.position;
                if (std::max(std::abs(at.x), std::abs(at.y)) + 1.5f * reach + 1.f > 2000.f)
                    throw std::runtime_error("static body outside the world: " + d.identity);
                auto &group = groups[std::size_t(i)];
                group.from = b2Min(group.from, at - b2Vec2(reach, reach));
                group.to = b2Max(group.to, at + b2Vec2(reach, reach));
                ++group.bodies;
            }
        // A group has its bodies while it meets the box of the camera's view: 90 m deep, its far corners within 130 m.
        int all = 0, most = 0;
        for (const auto &group : groups)
            all += group.bodies;
        for (float x = -2000.f; x <= 2000.f; x += 10.f)
            for (float y = -2000.f; y <= 2000.f; y += 10.f) {
                int here = 0;
                for (const auto &group : groups)
                    if (group.bodies && group.from.x < x + 135.f && group.to.x > x - 135.f && group.from.y < y + 135.f &&
                        group.to.y > y - 135.f)
                        here += group.bodies;
                most = std::max(most, here);
            }
        std::cout << "static bodies of the city: " << all << " in " << groups.size() << " groups, at most " << most
                  << " near one place\n";
        if (most > b2_maxProxies / 2)
            throw std::runtime_error("The static bodies near one place leave too few proxies for the rest.");
    }
    // A new process: Application::Quit, then everything again over the same saves.
    void restart() {
        p.reset();
        down = {};
        finger.reset();
        menuFrames = 0;
        p = std::make_unique<Program>(assets, saves, std::uint32_t(random()), sounds);
    }
    int menuFrames = 0;
    // Menus::Map::Update's confirmed quit, which the pause menu alone offers.
    void quit() {
        key(VK_APPS, true);
        for (int i = 0; i < 40 && p->world && !mapOpen(); ++i) {
            if (i == 2)
                key(VK_APPS, false);
            step();
        }
        if (!p->world || !mapOpen())
            return;
        note("quit to the main menu");
        p->toMainMenu();
        p->retired.reset();
    }
    void end() {
        note("the program ends");
        if (roll(2)) { // the window is closed: closeApplication of startup_loop.cpp
            p->application.pause();
            p->application.saveOnQuit();
        }
        restart();
    }
    void weapon() {
        const int type = 1 + roll(9);
        auto &weapons = *s().weaponManager();
        weapons.unlockWeapon(type);
        if (const auto ammo = weapons.getWeaponInList(type)->ammoType(); ammo >= 0 && ammo != 6)
            weapons.setAmmo(ammo, 1 + roll(60));
        s().playerWeaponHost().hudSwitchWeapon(type);
        s().playerWeaponHost().characterSwitchWeapon();
        note("weapon", std::to_string(type));
    }
    void besideCar() {
        auto cars = around<RetailVehicle>(20000.f, true);
        cars.erase(std::remove_if(cars.begin(), cars.end(), [](RetailVehicle *c) { return !c->pooledScene().leftDoor || !c->body(); }),
                   cars.end());
        if (cars.empty() || seated())
            return;
        auto &car = *cars[std::size_t(roll(int(cars.size())))];
        const auto door = car.pooledScene().leftDoor->absolute();
        const auto right = car.getRight();
        player().setPosition({door[12] + 75.f * right[0], door[13] + 75.f * right[1], door[14] + 75.f * right[2]});
        key('E', false);
        step();
        if (!p->world)
            return;
        key('E', true);
        note("beside a car", car.name() ? car.name() : "");
    }
    void mission() {
        const auto *scripts = s().host().scripts();
        auto *mission = s().host().mission();
        if (!scripts || !mission || mission->getState() == 4)
            return;
        std::vector<std::uint32_t> open;
        (void)retailGetAvailableMissionScripts(scripts->vm(), mission, open);
        if (roll(3) == 0 || open.empty()) {
            const int script = roll(int(scripts->vm().scriptCount()));
            note("jump to script", std::to_string(script));
            (void)retailWorldMenuResetGame(s(), true, script);
            return;
        }
        const auto script = open[std::size_t(roll(int(open.size())))];
        note("start the mission of script", std::to_string(script));
        retailWorldMenuStartMissionScript(s(), script, p->application.menuStatics().skipFadeIn);
    }
    void event() {
        const auto reach = [&] { return 1000.f + float(roll(6000)); };
        switch (roll(28)) {
        case 0: case 1: // somebody dies, by the player or by nobody
            if (auto people = around<RetailNpc>(reach(), true); !people.empty()) {
                auto *npc = people[std::size_t(roll(int(people.size())))];
                RetailLevelObject *by = roll(3) ? &player() : nullptr;
                note("kill", std::to_string(npc->metatype()) + (npc->name() ? std::string(" ") + npc->name() : ""));
                npc->applyDamage(100000, by, true);
            }
            break;
        case 2: case 3: // everybody near is hurt
            note("hurt everybody");
            for (auto *npc : around<RetailNpc>(reach(), true))
                if (!npc->isDead())
                    npc->applyDamage(20 + roll(200), &player(), true);
            break;
        case 4: case 5: // cars burn and explode in the crowd
        {
            const auto cars = around<RetailVehicle>(reach(), true);
            note("burn cars", std::to_string(cars.size()));
            for (auto *car : cars)
                if (roll(3) == 0)
                    car->applyDamage(100000);
            break;
        }
        case 6: // an explosion where the player stands
            note("explosion");
            retailApplyExplosionDamage(s().explosionHost(), &player(), player().getPosition(), 500.f + float(roll(1500)), 50 + roll(3000));
            break;
        case 7: case 8: {
            const int level = roll(6);
            note("wanted", std::to_string(level));
            rows().setWantedLevel(level);
            rows().processWantedLevel();
            break;
        }
        case 9: case 10: case 11:
            besideCar();
            break;
        case 12: case 13:
            weapon();
            break;
        case 14:
            if (roll(missions) == 0)
                mission();
            break;
        case 15:
            if (roll(5) == 0) {
                note("the player dies");
                player().applyDamage(100000, nullptr, true);
            }
            break;
        case 16: // far away at once: what was near is taken away
            farAway();
            break;
        case 17: // onto what lies about
        {
            const auto items = around<RetailItem>(20000.f, false);
            if (items.empty() || seated())
                break;
            note("to an item");
            player().setPosition(items[std::size_t(roll(int(items.size())))]->getPosition());
            break;
        }
        case 18:
            note("heal");
            player().setHealth(player().getMaxHealth());
            break;
        case 19:
            if (roll(8) == 0)
                quit();
            break;
        case 20:
            if (roll(20) == 0)
                end();
            break;
        case 21: // a door opens, a driver goes
            for (auto *car : around<RetailVehicle>(reach(), true))
                if (roll(4) == 0)
                    car->applyDamage(10 + roll(300));
            note("hurt cars");
            break;
        case 22: // another window, or the sleep of the machine
            if (roll(3) == 0) {
                note("the application pauses");
                p->application.pause();
                p->clock.now += std::uint32_t(roll(5000));
                p->application.resume();
            }
            break;
        case 23: // somebody whom a script knows by name
        {
            std::vector<RetailNpc *> named;
            for (auto *npc : around<RetailNpc>(100000.f, true))
                if (npc->name())
                    named.push_back(npc);
            if (named.empty() || roll(3) != 0)
                break;
            auto *npc = named[std::size_t(roll(int(named.size())))];
            note("kill by name", npc->name());
            npc->applyDamage(100000, &player(), true);
            break;
        }
        case 24:
            if (roll(3) == 0)
                shop();
            break;
        case 25:
            if (roll(4) == 0)
                holdTheSave();
            break;
        case 26:
            if (sounds && roll(4) == 0) {
                static constexpr std::array<MMRESULT, 4> results{MMSYSERR_NODRIVER, MMSYSERR_INVALHANDLE, MMSYSERR_ERROR, MMSYSERR_BADDEVICEID};
                note("the sound output is gone");
                output::unplug(results[std::size_t(roll(int(results.size())))]);
            }
            break;
        case 27: // a car of any kind, as the car rental delivers it
            if (roll(4) == 0) {
                std::vector<int> kinds;
                for (int metatype = 0; metatype < int(s().tables().category.size()); ++metatype)
                    if (s().tables().category[std::size_t(metatype)] == 3)
                        kinds.push_back(metatype);
                const int kind = kinds[std::size_t(roll(int(kinds.size())))];
                note("rent a car", std::to_string(kind));
                retailWorldMenuRentVehicle(s(), kind);
            }
            break;
        }
    }
};

int stress(const std::filesystem::path &assets, const std::filesystem::path &saves, std::uint32_t seed, int frames,
           std::map<std::string, int> &counts) {
    auto run = std::make_unique<Stress>(assets, saves, seed);
    try {
        run->run(frames);
        for (const auto &[what, count] : run->counts)
            counts[what] += count;
        std::cout << "seed " << seed << ": " << frames << " frames, at most " << run->proxies << " proxies\n" << std::flush;
        run.reset();
    } catch (const std::exception &error) {
        std::cerr << "SEED " << seed << " STOPPED: " << error.what() << '\n' << (run ? run->report() : "") << std::flush;
        session_test::removeTestDirectories();
        std::_Exit(1); // the world is in the middle of its frame
    }
    return 0;
}
} // namespace

int main(int argc, char **argv) {
    session_test::installTestCleanup();
    if (argc < 3 || std::string(argv[1]) != "--assets") {
        std::cerr << "session_stress_test --assets <folder> [<first seed> <last seed> <frames>]\n";
        return 2;
    }
    const int first = argc > 3 ? std::stoi(argv[3]) : 3, last = argc > 4 ? std::stoi(argv[4]) : 4;
    const int frames = argc > 5 ? std::stoi(argv[5]) : 1000;
    std::map<std::string, int> counts;
    const auto saves = session_test::freshTestDirectory("og765_stress");
    output::install();
    if (argc <= 3) {
        const auto found = [&](const char *name, bool (Stress::*run)(), std::string what) {
            const auto begin = std::chrono::steady_clock::now();
            bool passed = false;
            try {
                passed = (Stress(argv[2], saves, 1).*run)();
            } catch (const std::exception &error) {
                what = error.what();
            }
            if (!passed) {
                std::cerr << name << ": " << what << '\n';
                session_test::removeTestDirectories();
                std::_Exit(1);
            }
            std::cout << name << ": passed in "
                      << std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() << " s\n"
                      << std::flush;
        };
        found("An officer's weapon that is destroyed while the list of the last frame names it", &Stress::weaponLeavesTheList,
              "it was drawn, or no line in the log says that it was left out");
        found("A burning car with the Player in it, far from the picture", &Stress::burningCarStays,
              "no line in the log says that it stayed");
    }
    for (int seed = first; seed <= last; ++seed) {
        for (const auto &file : std::filesystem::directory_iterator(saves))
            std::filesystem::remove_all(file); // each seed begins without a save
        stress(argv[2], saves, std::uint32_t(seed), frames, counts);
    }
    for (const auto &[what, count] : counts)
        std::cout << "  " << what << ": " << count << '\n';
    return 0;
}
