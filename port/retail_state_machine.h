#pragma once

// OG-249: the application state machine (STATE_MACHINE.md).
//
// The owner is the original StateMachine itself: ai/StateMachine.cpp of the decompilation, compiled
// natively with games/gangstar-wch-patches/0002-win32-state-machine.patch (the STLport vector growth
// becomes a native array; every statement of update / draw / popState / _pushState / _switchState /
// ~StateMachine is the decompiled one). The original instance is StateMachine::getInstance()'s
// function-local static 0x4b6908, stored at Application +0x40 by Application::Init (0x2d566a GOT
// call of getInstance 0x2d44c5, 0x2d566c store); Application::_Update 0x2d4a00 calls its
// update(delta) (vt+8, 0x2d4a38), Application::Quit 0x2d4cd0 pops it empty before
// GS3DStuff::tearDown. Natively the application owns one StateMachine and lends it to the world
// session (RetailWorldSessionOwners::stateMachine).
//
// Verified from the disassembly (and by tests/retail_state_machine_original.inc):
//   switchState<T> (GS3DStuff 0x2e2be9): operator new(sizeof T), T() BEFORE _switchState, so the new
//       state's C++ constructor runs before the old state's dtor callback.
//   _switchState 0x2d6649: while the stack is not empty: top->dtor(sm) (vt+0xc), then the deleting
//       destructor (vt+4) when the pointer is not NULL, then pop; then _pushState(value).
//   _pushState 0x2d65dd: top->pause(sm) (vt+0x10) when the stack is not empty, push_back, then
//       the new top's ctor(sm) (vt+8).
//   popState 0x2d63f9: nothing on an empty stack; else top->dtor(sm), delete, pop, then the new
//       top's resume(sm) (vt+0x14) when one is left.
//   update(double) 0x2d6369: timestamp = value (+0x18), then top->update(sm) (vt+0x18).
//   pushState<T>: operator new(sizeof T), T(), _pushState.
// A state's update may switch states: GSLoading::update 0x2e2c09 calls switchState<GS3DStuff> with
// its own StateMachine argument, which deletes the GSLoading while its update is still on the stack;
// GSLoading::update reads no member after that call (0x2e2c80 -> 0x2e2c30 reads only the stack guard).
//
// StateBase (core/StateBase.h) is the original vtable: ~StateBase, ctor, dtor, pause, resume, update,
// draw, draw2d, sleep, wakeup, isDrawable, isKindOf (0x0 .. 0x30); the base bodies are the original
// empty ones (0x2dac98 .. 0x2dacc0).

#include "StateMachine.h"
#include "retail_events.h"
#include "retail_sprite.h"
#include "retail_world_load.h"

#include <cstdint>
#include <functional>
#include <memory>

class FileSystemBase;

// ---------------------------------------------------------------- GSLoading
// m_background 0x4b6ee8: the ASprite GSLoading::ctor 0x2e2ce5 creates on the first entry
// (`new ASprite("./splash.bsprite")` 0x349ac1, operator new(0x34)) and never deletes.
struct RetailLoadingBackground {
    RetailSprite sprite;
    // ASprite +0x21: the ASprite(const char*) constructor stores 1 (0x349b02); GSLoading::ctor clears
    // it at every entry (0x2e2d08). ASprite::PaintModule 0x349ec6 reads it when it paints a module.
    bool unknown33 = true;
};
// ASprite::ASprite("./splash.bsprite") over the resource (a missing or unreadable resource throws).
std::unique_ptr<RetailLoadingBackground> retailLoadLoadingBackground(FileSystemBase &);

// The application part of GSLoading: m_background and GSLoading::draw's video driver calls (OG-151:
// vulkan.cpp paints the frames). Each method names its original call; no defaults.
class RetailLoadingScreen {
  public:
    virtual ~RetailLoadingScreen() = default;
    virtual RetailLoadingBackground *background() = 0;       // m_background (NULL before the first ctor)
    virtual RetailLoadingBackground &createBackground() = 0; // m_background = new ASprite("./splash.bsprite")
    // GSLoading::draw: Application +0x24 device vt+0x18 (the video driver), driver vt+0x28; the three
    // ASprite::PaintFrame(frame, 0, 0, 0) 0x34a0f1 calls; device vt+0x18, driver vt+0x2c.
    virtual void beginDraw() = 0;
    virtual void paintFrame(const RetailLoadingBackground &, std::int32_t frame, std::int32_t x, std::int32_t y,
                            std::int32_t flags) = 0;
    virtual void endDraw() = 0;
};

// Every callee of GSLoading::ctor 0x2e2ce5 / dtor 0x2e2c99 / draw 0x2e2d45 besides the loader: the
// application's TouchScreenBase and MenuManager, and the RetailLoadingScreen. No defaults.
class RetailGSLoadingHost {
  public:
    virtual ~RetailGSLoadingHost() = default;
    virtual void disableTouchScreen() = 0; // Application +0x2c, TouchScreenBase::disable 0x34c5e9
    virtual void enableTouchScreen() = 0;  // TouchScreenBase::enable 0x34c5dd
    virtual void clearTouchScreen() = 0;   // TouchScreenBase::clear 0x34c399
    virtual void setText(std::int32_t slot, std::int32_t id) = 0;  // MenuManager::setText(eText, int, NULL) 0x2e564d
    virtual void setText(std::int32_t slot, const char *text) = 0; // MenuManager::setText(eText, const char*, NULL) 0x2e51fd
    virtual RetailLoadingScreen &screen() = 0;
    // GSLoading::s_bGameLoaded 0x4b6eec = 1 (0x2e2cc2): the world loader's word (RetailWorldLoader::setGameLoaded).
    virtual void setGameLoaded() = 0;
    // GSLoading::update 0x2e2c09 is RetailLoadingState::update (retail_world_load.h) over the world loader
    // (GS3DStuff::load and its statics) and the RetailLoadingHost (setText(8), TouchScreenBase::clear,
    // switchState<GS3DStuff>): the owner of both runs it over the given words.
    virtual void loadingUpdate(RetailLoadingState &) = 0;
};

struct RetailGSLoadingOwners {
    // GSLoading +4 / +8 (step, percent). Native deviation (documented): the words live in the owner
    // (the world session) instead of the 12-byte state, so the final step stays observable after
    // ~GSLoading; GSLoading::ctor zeroes them at every entry as the original does.
    RetailLoadingState &state;
    RetailGSLoadingHost &callees; // ctor / dtor / update / draw
};

// GSLoading (12 bytes: vtable, +4 step, +8 percent; GSLoading() 0x2e2dd1 stores only the vtable).
class RetailGSLoading final : public StateBase {
  public:
    // `released` runs from the destructor (the owner forgets its live state); may be empty.
    explicit RetailGSLoading(const RetailGSLoadingOwners &, std::function<void()> released = {});
    ~RetailGSLoading() override; // ~GSLoading 0x2e2f41: vtable stores only

    // 0x2e2ce5: TouchScreenBase::disable; m_background = new ASprite("./splash.bsprite") when NULL;
    // m_background +0x21 = 0; step = percent = 0; MenuManager::setText(7, 0x5000, NULL).
    void ctor(const StateMachine *) override;
    // 0x2e2c99: setText(7, -1, NULL); setText(8, (const char*)NULL, NULL); s_bGameLoaded = 1;
    // TouchScreenBase::clear; TouchScreenBase::enable.
    void dtor(const StateMachine *) override;
    // 0x2e2c09: RetailGSLoadingHost::loadingUpdate (RetailLoadingState::update: one GS3DStuff::load step,
    // or the 14..17 count and, at 17, switchState<GS3DStuff>, which deletes this state).
    void update(StateMachine *) override;
    // 0x2e2d45: beginDraw, PaintFrame(0), PaintFrame(1), PaintFrame((int)((float)percent / 5.0f + 2.0f)),
    // endDraw; every PaintFrame at (0, 0) with flags 0.
    void draw(const StateMachine *) override;
    bool isKindOf(int kind) override { return kind == 17 || StateBase::isKindOf(kind); } // 0x2e2b09

    // GSLoading::draw's progress frame (__aeabi_i2f, fdiv 5.0f, fadd 2.0f, f2iz).
    static std::int32_t progressFrame(std::int32_t percent);
    // Native: true once ctor(sm) ran (_pushState calls it after the push, so the machine owns the state).
    bool entered() const { return enteredFlag; }

  private:
    RetailGSLoadingOwners o;
    std::function<void()> releasedCallback;
    bool enteredFlag = false;
};

// ---------------------------------------------------------------- GS3DStuff
// The callees of GS3DStuff's state methods. Each names its original call; no defaults.
class RetailGS3DStuffHost {
  public:
    virtual ~RetailGS3DStuffHost() = default;
    virtual RetailEventManager &events() = 0;       // Application +0x38 EventManager (~GS3DStuff detach)
    virtual std::int32_t playerAmbientSound() = 0;  // PlayerTest::GetPlayer 0x300dc9 ->getAmbientSound 0x300e0d
    // SoundManager::getInstance 0x2d40cd, +0x8c = 1, playEx(id, NULL, true, 1.0f, 0, true, 1.0f, NULL)
    // 0x352b69, +0x8c = 0.
    virtual void playAmbientSound(std::int32_t id) = 0;
    virtual void showHud() = 0;                     // Application +0x4c CHudManager::show 0x3235b1
    virtual void clearTouchScreen() = 0;            // Application +0x2c TouchScreenBase::clear 0x34c399
    virtual std::uint32_t realTime() = 0;           // Application +0x24 device->getTimer()->getRealTime()
    virtual void setLastTime(std::uint32_t) = 0;    // GS3DStuff::lastTime
    virtual void renderLock() = 0;                  // Lock::getInstance 0x2fd1cd ->render 0x2fd291
};

// GS3DStuff (28 bytes: StateBase vtable +0, IEventReceiver vtable +4, +8..+0x13 not written by the
// constructor, +0x14 unknownFlag20, +0x15 drawable, +0x18 unknown24).
class RetailGS3DStuff final : public StateBase, public RetailEventReceiver {
  public:
    // GS3DStuff() 0x2dc6d9: the two vtables, +0x14 = 0, +0x15 = 0, +0x18 = 0 (nothing is attached).
    explicit RetailGS3DStuff(RetailGS3DStuffHost &, std::function<void()> released = {});
    // ~GS3DStuff 0x2e05a1: Application +0x38 EventManager::detach(4, this +4) 0x35488d.
    ~RetailGS3DStuff() override;

    // 0x2dbef9: SoundManager::getInstance, PlayerTest::GetPlayer()->getAmbientSound(), the bracketed
    // playEx (looping), CHudManager::show, TouchScreenBase::clear.
    void ctor(const StateMachine *) override;
    void dtor(const StateMachine *) override {} // 0x2dad05 (bx lr)
    // 0x2dc361 / 0x2dc32d: GS3DStuff::lastTime = device->getTimer()->getRealTime(); TouchScreenBase::clear.
    void resume(const StateMachine *) override;
    void wakeup(const StateMachine *) override;
    // 0x2e078d: the per-frame world update. It has no native owner yet: it throws at entry, naming its
    // first statements (Vehicle::initializeDriver of s_vehicle, SceneNodeManager::update(timestamp),
    // CameraManager camera, SpawnPoint::UpdateSpawnCenters, the GameObjectManager pass, PlayerTest::Update,
    // the WORLD_UPDATE.md physics leaf ...). See STATE_MACHINE.md "Next stop".
    void update(StateMachine *) override;
    void draw(const StateMachine *) override;      // 0x2db999: Lock::getInstance()->render()
    void draw2d(const StateMachine *) override {}  // 0x2dad59 (bx lr)
    bool isDrawable() override { return drawable; }                                // 0x2dacc5: byte +0x15
    bool isKindOf(int kind) override { return kind == 1 || StateBase::isKindOf(kind); } // GS3DStuff.h
    // IEventReceiver::onEvent 0x2dba89: printf("%i\n", id); id 4: puts("TOUCHSCREEN_PRESS").
    void onEvent(const RetailEvent &, RetailEventManager &) override;

    // Field views.
    bool unknownFlag20() const { return flag20; }
    bool isDrawableFlag() const { return drawable; }
    std::int32_t unknown24() const { return word24; }
    // Native: true once ctor(sm) ran (_pushState calls it after the push, so the machine owns the state).
    bool entered() const { return enteredFlag; }

  private:
    RetailGS3DStuffHost &host;
    std::function<void()> releasedCallback;
    bool enteredFlag = false;
    bool flag20 = false;     // +0x14
    bool drawable = false;   // +0x15
    std::int32_t word24 = 0; // +0x18
};

// ---------------------------------------------------------------- pushState<GS*Menu>
// StateMachine::pushState<T> for the GS* menu states: operator new(sizeof T), T(), _pushState. Every
// listed menu state class is unported, so each push throws std::logic_error at T(), naming the push
// and the constructor; nothing is allocated or pushed and the stack is unchanged.
class RetailApplicationStates {
  public:
    explicit RetailApplicationStates(StateMachine &machine) : sm(machine) {}
    StateMachine &machine() { return sm; }

    [[noreturn]] void pushInGameMenu();     // 0x2d40ad: new(0x14), GSInGameMenu() 0x2e2941
    [[noreturn]] void pushWeaponShopMenu(); // 0x305cd9: new(4), GSWeaponShopMenu() 0x2e3bfd
    [[noreturn]] void pushCarRepairMenu();  // 0x305cf9: new(0x18), GSCarRepairMenu() 0x2e16c5
    [[noreturn]] void pushCarRentalMenu();  // 0x305d35: new(4), GSCarRentalMenu() 0x2e12dd

  private:
    StateMachine &sm;
};
