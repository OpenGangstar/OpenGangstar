// OG-125: the original control layer against original execution. Every scenario in
// retail_controls_original.inc was run through the retail ARM code (CControlManager, the
// control handlers, AnalogStick, Wheel, VirtualButton, ToggleButton, SlideControl, with the
// original TouchScreenBase and EventManager) under unicorn; the port replays the same
// operations and must raise the same events, make the same external calls and reach the same
// state. CONTROLS.md has the evidence.
//
// OG-328: AnalogStick::draw2d 0x326495, Wheel::draw2d 0x32ccf5 and SlideControl::draw2d 0x32b42d against the
// original execution in retail_controls_draw_original.inc (port/build/reviews/OG-328/og328_oracle.py), and the
// CHudManager slots of RetailHud::bindControls over RetailControlHudDrawables.
#include "retail_controls.h"

#include "TouchScreenBase.h"
#include "filesystem.h"
#include "retail_camera.h"
#include "retail_hud_test_input.h"
#include "retail_sprite.h"
#include "win32_touch.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "retail_controls_original.inc"
#include "retail_controls_draw_original.inc"

int checks = 0;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, 4);
    return out;
}
float real(uint32_t value)
{
    float out;
    std::memcpy(&out, &value, 4);
    return out;
}

// A concrete TouchScreenBase with the original 480 x 320 bounds and getID exposed.
struct TestScreen final : TouchScreenBase {
    short getLeftBound() const override { return 0; }
    short getTopBound() const override { return 0; }
    short getRightBound() const override { return 479; }
    short getBottomBound() const override { return 319; }
    long id(long externalId) { return getID(externalId); }
};

using Row = std::vector<uint32_t>;
std::vector<Row>* trace = nullptr;

// Host state the original keeps in PlayerTest, Vehicle, CHudManager and ScriptManager memory.
struct Host final : RetailControlHost {
    // Configuration (og125_gen.py CFG order).
    std::array<int32_t, 20> cfg{0, 0, 0, 100, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0};
    uint32_t time = 0;
    std::array<bool, 4> movementKeys{};
    bool combatMode = false;
    std::array<float, 3> vehicleControls{};
    bool vehicleRadio = false;
    bool toggled = true;
    uint32_t radioFlags = 0;
    int32_t follow = 0;
    bool screenPressed = false;
    static constexpr RetailControlObject car = 0x1000;

    int32_t& value(int32_t key) { return cfg[size_t(key)]; }
    void set(int32_t key, int32_t v)
    {
        value(key) = v;
        if (key == 6) combatMode = v != 0;
        if (key == 11) toggled = v != 0;
        if (key == 18) vehicleRadio = v != 0;
        if (key == 19) screenPressed = v != 0;
    }
    void call(std::initializer_list<uint32_t> row) { trace->push_back(Row{101}), trace->back().insert(trace->back().end(), row); }

    bool inCinematic() override { return value(1) != 0; }
    bool raceStarting() override { return value(7) == 1; }
    bool tutorialsEnabled() override { return value(12) != 0; }
    void skipCutscene() override
    {
        call({35, 214});
        call({32});
        screenPressed = false;
    }
    uint32_t realTime() override { return time; }
    bool playerExists() override { return value(16) != 0; }
    uint32_t playerFlags240() override { return uint32_t(value(2)); }
    int32_t playerHealth() override { return value(3); }
    bool playerIsDown() override { return value(4) != 0; }
    bool playerTargetLocked() override { return value(5) != 0; }
    bool playerCombatMode() override { return combatMode; }
    void setPlayerCombatMode(bool v) override { combatMode = v; }
    int32_t playerWeaponType() override { return value(0); }
    int32_t currentWeaponType() override { return value(0); }
    RetailControlObject playerVehicle() override { return value(17) ? car : 0; }
    void goFromCombatToIdle() override { call({10}); }
    void goToCombatIdle() override { call({11}); }
    void startDriving() override { call({12}); }
    void setMovementKey(int32_t index, bool v) override { movementKeys.at(size_t(index)) = v; }
    void stopMoving(bool fast) override { call({1, fast}); }
    void resumeAttacking() override { call({2}); }
    void move(float direction, float magnitude) override { call({3, bits(direction), bits(magnitude)}); }
    void attack(bool first) override { call({4, first}); }
    void toggleLock() override { call({5}); }
    void initDriving(bool v) override { call({6, v}); }
    void switchWeapon(bool v) override { call({7, v}); }
    bool hasClosestShop() override { return value(15) != 0; }
    void triggerClosestShop() override { call({8, 1}); }
    void stopDriving(int32_t state, bool left) override { call({33, uint32_t(state), left}); }
    void exitVehicleToSidewalk(RetailControlObject) override { call({34}); }
    void rotatePlayer(float angle) override { call({36, bits(angle)}); }
    void hudWalking() override { call({13}); }
    void hudDriving() override { call({14}); }
    void hudSniping() override { call({15}); }
    void minimapFollow(RetailControlCameraTarget target) override { follow = int32_t(target); }
    void setRadioToggle(bool v) override
    {
        toggled = v;
        radioFlags = v ? radioFlags & ~1u : radioFlags | 1u;
    }
    bool radioToggleToggled() override { return toggled; }
    bool vehicleRadioOn(RetailControlObject) override { return vehicleRadio; }
    void setVehicleRadioOn(RetailControlObject, bool v) override { vehicleRadio = v; }
    void vehicleAccelerate(RetailControlObject, float v) override { call({16, bits(v)}); }
    void vehicleBrake(RetailControlObject, float v) override { call({17, bits(v)}); }
    void vehicleTurn(RetailControlObject, bool positive, float v) override { call({18, positive, bits(v)}); }
    void vehicleShoot(RetailControlObject) override { call({19}); }
    void setVehicleControl(RetailControlObject vehicle, int32_t index, float v) override
    {
        require(vehicle == car, "vehicle control on another vehicle");
        vehicleControls.at(size_t(index)) = v;
    }
    bool vehicleExitBlocked(RetailControlObject) override { return value(8) != 0; }
    bool vehicleCanExit(RetailControlObject, bool left) override { return value(left ? 9 : 10) != 0; }
    void cameraEnterMode(int32_t mode, RetailControlCameraTarget target, float transition, int32_t flags) override
    {
        call({uint32_t(20), uint32_t(mode), uint32_t(target), bits(transition), uint32_t(flags)});
    }
    void cameraUpdateUpVector(float angle) override { call({21, bits(angle)}); }
    void fpsZoom(int32_t fov) override { call({22, uint32_t(fov)}); }
    void fpsIncVerticalAngle(float v) override { call({23, bits(v)}); }
    int32_t orientation() override { return value(14); }
    void pauseAllSounds() override { call({24}); }
    void pushInGameMenu() override { call({25}); }
    void playRadio(int32_t station) override { call({26, uint32_t(station)}); }
    void stopRadio() override { call({27}); }
    void nextRadioStation() override { call({28}); }
    void setTutorialIds(int32_t a, int32_t b) override { call({29, uint32_t(a), uint32_t(b)}); }
    int32_t menuDepth() override { return value(13); }
    void popAllMenus(bool v) override { call({30, v}); }
    void pushMenu(const char* name, bool v) override
    {
        uint32_t sum = 0;
        for (const char* c = name; *c; ++c) sum += uint8_t(*c);
        call({31, sum, v});
    }
    void debugKey(RetailControlHandlerKind handler, int32_t key, bool pressed) override
    {
        call({200, uint32_t(handler), uint32_t(key), pressed});
    }
};

struct Recorder final : RetailEventReceiver {
    void onEvent(const RetailEvent& event, RetailEventManager&) override
    {
        const int32_t id = event.eventId();
        Row row{100, uint32_t(id)};
        if (id == RetailControlEventId::keyboard) {
            const auto& e = static_cast<const RetailKeyboardEvent&>(event);
            row.insert(row.end(), {e.character, uint32_t(e.key), e.pressed});
        } else if (id == RetailControlEventId::accelerometer) {
            const auto& e = static_cast<const RetailAccelerometerEvent&>(event);
            row.insert(row.end(), {bits(e.x), bits(e.y), bits(e.z)});
        } else if (id == RetailControlEventId::stickMove || id == RetailControlEventId::stickReleased) {
            const auto& e = static_cast<const RetailStickEvent&>(event);
            row.insert(row.end(), {bits(e.direction), bits(e.magnitude)});
        } else if (id == RetailControlEventId::virtualButton) {
            const auto& e = static_cast<const RetailVirtualButtonEvent&>(event);
            row.insert(row.end(), {uint32_t(e.action), uint32_t(e.buttonType)});
        } else {
            const auto& e = static_cast<const RetailAxisEvent&>(event);
            row.insert(row.end(), {e.positive, bits(e.amount)});
        }
        trace->push_back(row);
    }
};

std::string describe(const Row& row)
{
    std::ostringstream out;
    out << '[';
    for (size_t i = 0; i < row.size(); ++i) out << (i ? ", " : "") << row[i];
    out << ']';
    return out.str();
}

// The og125_oracle.py World: recorder, elements, manager, in that order.
struct Scene {
    explicit Scene(const RetailSprite& sprite)
    {
        RetailControlManager::sniperTutorialShown = false;
        RetailControlManager::cameraTutorialShown = false;
        for (int32_t id = 0; id < 16; ++id) events.attach(id, &recorder);
        stick = std::make_unique<RetailAnalogStick>(sprite, 0, 1, screen, events);
        wheel = std::make_unique<RetailWheel>(sprite, 115, screen, events);
        const std::array<std::array<int32_t, 2>, 4> buttons{{{104, 0}, {105, 2}, {106, 4}, {107, 5}}};
        for (const auto& [frame, type] : buttons)
            this->buttons.push_back(std::make_unique<RetailVirtualButton>(sprite, frame, type, true, screen, events));
        slideV = std::make_unique<RetailSlideControl>(sprite, 100, 101, RetailSlideControl::vertical, screen, events);
        slideH = std::make_unique<RetailSlideControl>(sprite, 102, 103, RetailSlideControl::horizontal, screen, events);
        toggle = std::make_unique<RetailHudToggleButton>(sprite, 145, 147);
        toggle->input = &toggleInput;
        exit = std::make_unique<RetailVirtualButton>(sprite, 133, 10, true, screen, events);
        manager = std::make_unique<RetailControlManager>(host, events);
    }
    ~Scene() { manager.reset(); }

    RetailHudElement& element(int32_t index)
    {
        switch (index) {
        case 0: return *stick;
        case 1: return *wheel;
        case 6: return *slideV;
        case 7: return *slideH;
        case 8: return *toggle;
        case 9: return *exit;
        default: return *buttons.at(size_t(index - 2));
        }
    }

    void elementOp(int32_t index, int32_t action, int32_t arg)
    {
        auto& e = element(index);
        switch (action) {
        case 0:
            if (index == 0) stick->update(0);
            else if (index == 1) wheel->update(0);
            else if (index == 6) slideV->update(0);
            else if (index == 7) slideH->update(0);
            else if (index == 8) toggle->update();
            else static_cast<RetailVirtualButton&>(e).update();
            break;
        case 1: e.processTouch(arg); break;
        case 2: e.processTouchRelease(); break;
        case 3:
            if (index == 0) stick->reset();
            else if (index == 6) slideV->reset();
            else if (index == 7) slideH->reset();
            else e.reset();
            break;
        case 4: e.show(); break;
        case 5: e.hide(); break;
        case 6: stick->switchMode(RetailAnalogStick::Mode(arg)); break;
        case 7: e.wasInRegionLastFrame = arg != 0; break;
        case 8: toggle->toggled = arg != 0; break;
        default: throw std::runtime_error("unknown element action");
        }
    }

    void managerOp(int32_t action, int32_t arg)
    {
        auto& m = *manager;
        switch (action) {
        case 0: m.update(); break;
        case 1: m.lock(); break;
        case 2: m.unlock(); break;
        case 3: m.enterCar(arg != 0); break;
        case 4: m.exitCar(arg != 0); break;
        case 5: m.enterSniping(arg != 0); break;
        case 6: m.exitSniping(arg != 0); break;
        case 7: m.enterCombat(); break;
        case 8: m.exitCombat(); break;
        case 9: m.init(); break;
        case 10: m.driving().disableAccelerometer(); break;
        case 11: m.driving().accelerometer = arg != 0; break;
        default: throw std::runtime_error("unknown manager action");
        }
    }

    void raise(const std::vector<int32_t>& op)
    {
        const int32_t id = op.at(1);
        const auto word = [&](size_t i) { return i + 2 < op.size() ? uint32_t(op[i + 2]) : 0u; };
        switch (id) {
        case 0: events.raise(RetailKeyboardEvent(word(0), int32_t(word(1)), word(2) != 0)); break;
        case 6: events.raise(RetailAccelerometerEvent(real(word(0)), real(word(1)), real(word(2)))); break;
        case 7:
        case 8: events.raise(RetailStickEvent(id, real(word(0)), real(word(1)))); break;
        case 13: events.raise(RetailVirtualButtonEvent(int32_t(word(0)), int32_t(word(1)))); break;
        case 9: case 10: case 11: case 12: case 14: case 15:
            events.raise(RetailAxisEvent(id, word(0) != 0, real(word(1))));
            break;
        default: events.raise(RetailEvent(id)); break;
        }
    }

    Row snapshot()
    {
        auto& m = *manager;
        Row row{102, uint32_t(m.active()), m.locked, m.combatTimestamp, m.attackReleaseTime, m.attackPressTimestamp,
                m.meleeReleaseTime, uint32_t(m.meleeCombo), m.meleePressRaised, m.meleeRecent, m.attackHeldLong,
                m.onFoot().stickEnabled, m.onFoot().stickMoved, uint32_t(m.onFoot().attackState),
                m.driving().vehicle != 0, m.driving().accelerometer, m.driving().unknown17, uint32_t(m.driving().cameraSetting)};
        for (const float f : m.driving().filter) row.push_back(bits(f));
        row.insert(row.end(), {uint32_t(m.sniper().attackState), uint32_t(m.sniper().fov)});
        for (const bool k : host.movementKeys) row.push_back(k);
        row.push_back(host.combatMode);
        for (const float f : host.vehicleControls) row.push_back(bits(f));
        row.insert(row.end(), {host.vehicleRadio, host.toggled, host.radioFlags & 1u, uint32_t(host.follow), host.screenPressed,
                               RetailControlManager::sniperTutorialShown, RetailControlManager::cameraTutorialShown});
        for (int32_t i = 0; i < 10; ++i) {
            const auto& e = element(i);
            row.insert(row.end(), {e.flags, e.wasInRegionLastFrame});
            if (i == 0)
                row.insert(row.end(), {uint32_t(stick->stickRadius), bits(stick->angle), stick->positiveX, stick->positiveY,
                                       bits(stick->amount), bits(stick->handleX), bits(stick->handleY), bits(stick->drawOriginX),
                                       bits(stick->drawOriginY), bits(stick->drawPositionX), bits(stick->drawPositionY),
                                       uint32_t(stick->mode), uint32_t(stick->mode)});
            else if (i == 1)
                row.insert(row.end(), {wheel->positiveDirection, bits(wheel->displacement)});
            else if (i == 6 || i == 7) {
                const auto& s = i == 6 ? *slideV : *slideH;
                row.insert(row.end(), {bits(s.amount), bits(s.knobX), bits(s.knobY), s.positiveY, s.positiveX});
            } else if (i == 8)
                row.push_back(toggle->toggled);
        }
        return row;
    }

    Host host;
    TestScreen screen;
    RetailEventManager events;
    Recorder recorder;
    RetailControlHudInput toggleInput{screen, events};
    std::unique_ptr<RetailAnalogStick> stick;
    std::unique_ptr<RetailWheel> wheel;
    std::vector<std::unique_ptr<RetailVirtualButton>> buttons;
    std::unique_ptr<RetailSlideControl> slideV, slideH;
    std::unique_ptr<RetailHudToggleButton> toggle;
    std::unique_ptr<RetailVirtualButton> exit;
    std::unique_ptr<RetailControlManager> manager;
};

void invalidTouch(int32_t id) { trace->push_back(Row{101, 90, uint32_t(id)}); }

void originalScenarios(const RetailSprite& sprite)
{
    // Constructor geometry: flags, touch region, frame and the fields the touches read.
    {
        Scene scene(sprite);
        std::vector<Row> got;
        const auto base = [&](const RetailHudElement& e) {
            return Row{e.flags, bits(e.touchRegion[0]), bits(e.touchRegion[1]), bits(e.touchRegion[2]), bits(e.touchRegion[3]),
                       uint32_t(e.frame)};
        };
        auto row = base(*scene.stick);
        row.insert(row.end(), {uint32_t(scene.stick->stickRadius), bits(scene.stick->drawOriginX), bits(scene.stick->drawOriginY),
                               bits(scene.stick->drawPositionX), bits(scene.stick->drawPositionY), uint32_t(scene.stick->mode),
                               uint32_t(scene.stick->stickFrame)});
        got.push_back(row);
        row = base(*scene.wheel);
        row.insert(row.end(), {bits(scene.wheel->centerX), bits(scene.wheel->centerY), scene.wheel->maximumDisplacement});
        got.push_back(row);
        for (const auto& b : scene.buttons) {
            row = base(*b);
            row.push_back(uint32_t(b->buttonType));
            got.push_back(row);
        }
        for (const RetailSlideControl* s : std::array<const RetailSlideControl*, 2>{scene.slideV.get(), scene.slideH.get()}) {
            row = base(*s);
            row.insert(row.end(), {uint32_t(s->minimumX), uint32_t(s->maximumX), uint32_t(s->minimumY), uint32_t(s->maximumY),
                                   uint32_t(s->mode), bits(s->knobCenterX), bits(s->knobCenterY), s->firstRelative,
                                   uint32_t(s->handleFrame)});
            got.push_back(row);
        }
        row = base(*scene.toggle);
        row.insert(row.end(), {uint32_t(scene.toggle->buttonType), uint32_t(scene.toggle->inactiveFrame), scene.toggle->toggled});
        got.push_back(row);
        row = base(*scene.exit);
        row.push_back(uint32_t(scene.exit->buttonType));
        got.push_back(row);
        require(got.size() == controlGeometry.size(), "geometry count");
        for (size_t i = 0; i < got.size(); ++i)
            require(got[i] == controlGeometry[i], "geometry " + std::to_string(i) + ": " + describe(got[i]) + " want " +
                                                      describe(controlGeometry[i]));
    }
    retailControlInvalidTouch = invalidTouch;
    size_t rows = 0;
    for (const auto& scenario : controlScenarios) {
        std::vector<Row> got;
        trace = &got;
        {
            Scene scene(sprite);
            for (const auto& op : scenario.ops) {
                switch (op.at(0)) {
                case 1: scene.host.set(op.at(1), op.at(2)); break;
                case 2: scene.host.time = uint32_t(op.at(1)); break;
                case 3: {
                    const long slot = scene.screen.id(op.at(2));
                    const Point2D<short> point(short(op.at(3)), short(op.at(4)));
                    if (op.at(1) == 0) scene.screen.touchBegan(point, slot);
                    else if (op.at(1) == 1) scene.screen.touchMoved(point, slot);
                    else scene.screen.touchEnded(point, slot);
                    break;
                }
                case 4: scene.screen.update(double(op.at(1)) / 1000); break;
                case 5: scene.elementOp(op.at(1), op.at(2), op.size() > 3 ? op.at(3) : 0); break;
                case 6: scene.raise(op); break;
                case 7: scene.managerOp(op.at(1), op.size() > 2 ? op.at(2) : 0); break;
                case 8: got.push_back(scene.snapshot()); break;
                default: throw std::runtime_error("unknown op");
                }
            }
        }
        trace = nullptr;
        const auto& want = scenario.expected;
        for (size_t i = 0; i < std::max(got.size(), want.size()); ++i) {
            const Row empty;
            const Row& g = i < got.size() ? got[i] : empty;
            const Row& w = i < want.size() ? want[i] : empty;
            require(g == w, std::string(scenario.name) + " row " + std::to_string(i) + ": got " + describe(g) + " want " +
                                describe(w));
        }
        rows += want.size();
    }
    retailControlInvalidTouch = nullptr;
    // Every key code, pressed and released, in each handler: no effect, a control-layer effect,
    // or development-only work (debugKey), as the original classifies it by execution.
    size_t keys = 0;
    std::string mismatches;
    for (int32_t handler = 0; handler < 3; ++handler) {
        for (int32_t pressed = 1; pressed >= 0; --pressed) {
            const char* want = controlKeyClasses[handler][1 - pressed];
            for (int32_t key = 0; key < 256; ++key) {
                std::vector<Row> got;
                trace = &got;
                Scene scene(sprite);
                scene.events.raise(RetailEvent(99));
                if (handler == 1) scene.manager->enterCar(true);
                if (handler == 2) {
                    scene.host.set(0, 8);
                    scene.events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::pressed, 0));
                    scene.manager->unlock();
                    scene.host.set(0, 3);
                }
                const Row before = scene.snapshot();
                got.clear();
                scene.events.raise(RetailKeyboardEvent(0, key, pressed != 0));
                const Row after = scene.snapshot();
                char kind = '0';
                for (const auto& row : got) {
                    if (row[0] == 101 && row[1] == 200) kind = '2';
                    else if (row[0] == 101 && kind == '0') kind = '1';
                }
                if (kind == '0' && before != after) kind = '1';
                trace = nullptr;
                if (kind != want[key])
                    mismatches += "key " + std::to_string(key) + " handler " + std::to_string(handler) + " pressed " +
                                  std::to_string(pressed) + ": got class " + kind + " want " + want[key] + '\n';
                ++checks;
                ++keys;
            }
        }
    }
    require(mismatches.empty(), mismatches);
    std::cout << "Original keyboard classes matched: " << keys << " key events.\n";
    std::cout << "Original control scenarios matched: " << std::size(controlScenarios) << " scenarios, " << rows
              << " rows.\n";
}

// ---------------------------------------------------------------- native-only checks
// Handlers without the sprite: debug keys, null vehicle, the platform mapping and the
// camera release point through CHudManager's routing.
struct QuietHost final : RetailControlHost {
    std::vector<Row> calls;
    RetailControlObject vehicle = 0;
    bool cinematic = false, toggled = true; // OG-525: ScriptManager::isInCinematic, ToggleButton +0x40
    bool inCinematic() override { return cinematic; }
    bool raceStarting() override { return false; }
    bool tutorialsEnabled() override { return false; }
    void skipCutscene() override {}
    uint32_t realTime() override { return 0; }
    bool playerExists() override { return true; }
    uint32_t playerFlags240() override { return 0; }
    int32_t playerHealth() override { return 100; }
    bool playerIsDown() override { return false; }
    bool playerTargetLocked() override { return false; }
    bool playerCombatMode() override { return false; }
    void setPlayerCombatMode(bool) override {}
    int32_t playerWeaponType() override { return 3; }
    int32_t currentWeaponType() override { return 3; }
    RetailControlObject playerVehicle() override { return vehicle; }
    void goFromCombatToIdle() override {}
    void goToCombatIdle() override {}
    void startDriving() override {}
    void setMovementKey(int32_t i, bool v) override { calls.push_back({1, uint32_t(i), v}); }
    void stopMoving(bool) override {}
    void resumeAttacking() override {}
    void move(float, float) override {}
    void attack(bool) override {}
    void toggleLock() override {}
    void initDriving(bool) override {}
    void switchWeapon(bool) override {}
    bool hasClosestShop() override { return false; }
    void triggerClosestShop() override {}
    void stopDriving(int32_t, bool) override {}
    void exitVehicleToSidewalk(RetailControlObject) override {}
    void rotatePlayer(float) override {}
    void hudWalking() override {}
    void hudDriving() override {}
    void hudSniping() override {}
    void minimapFollow(RetailControlCameraTarget) override {}
    void setRadioToggle(bool) override {}
    bool radioToggleToggled() override { return toggled; }
    bool vehicleRadioOn(RetailControlObject) override { return false; }
    // OG-525: the driving handler's calls (300 radio store, 301 accelerate, 302 brake, 303 shoot, 304 / 305 play / stop).
    void setVehicleRadioOn(RetailControlObject v, bool on) override { calls.push_back({300, uint32_t(v), on}); }
    void vehicleAccelerate(RetailControlObject v, float a) override { calls.push_back({301, uint32_t(v), uint32_t(a)}); }
    void vehicleBrake(RetailControlObject v, float a) override { calls.push_back({302, uint32_t(v), uint32_t(a)}); }
    void vehicleTurn(RetailControlObject, bool, float) override {}
    void vehicleShoot(RetailControlObject v) override { calls.push_back({303, uint32_t(v)}); }
    void setVehicleControl(RetailControlObject, int32_t, float) override {}
    bool vehicleExitBlocked(RetailControlObject) override { return false; }
    bool vehicleCanExit(RetailControlObject, bool) override { return true; }
    void cameraEnterMode(int32_t, RetailControlCameraTarget, float, int32_t) override {}
    void cameraUpdateUpVector(float) override {}
    void fpsZoom(int32_t) override {}
    void fpsIncVerticalAngle(float) override {}
    int32_t orientation() override { return 0; }
    void pauseAllSounds() override {}
    void pushInGameMenu() override {}
    void playRadio(int32_t station) override { calls.push_back({304, uint32_t(station)}); }
    void stopRadio() override { calls.push_back({305}); }
    void nextRadioStation() override {}
    void setTutorialIds(int32_t, int32_t) override {}
    int32_t menuDepth() override { return 0; }
    void popAllMenus(bool) override {}
    void pushMenu(const char*, bool) override {}
    void debugKey(RetailControlHandlerKind h, int32_t key, bool pressed) override
    {
        calls.push_back({200, uint32_t(h), uint32_t(key), pressed});
    }
};

void nativeHandlers()
{
    QuietHost host;
    RetailEventManager events;
    RetailControlManager manager(host, events);
    events.raise(RetailEvent(99));
    // The on-foot development keys reach debugKey once each; the gameplay keys do not.
    for (const int32_t key : {int32_t('B'), int32_t('C'), int32_t('T'), 125, 126, 128}) {
        host.calls.clear();
        events.raise(RetailKeyboardEvent(0, key, true));
        require(host.calls == std::vector<Row>{{200, 0, uint32_t(key), 1}}, "on-foot debug key " + std::to_string(key));
    }
    host.calls.clear();
    events.raise(RetailKeyboardEvent(0, 'W', true));
    require(host.calls == std::vector<Row>{{1, 0, 1}}, "W sets movementKeys[0]");
    // The driving handler dereferences its vehicle: the port throws instead of crashing.
    bool threw = false;
    try {
        manager.enterCar(false);  // the original reads getVehicle()->flags344
    } catch (const RetailControlError&) {
        threw = true;
    }
    require(threw, "enterCar without a vehicle throws");
    host.vehicle = 0x10;
    manager.enterCar(false);
    manager.driving().vehicle = 0;
    threw = false;
    try {
        events.raise(RetailAxisEvent(RetailControlEventId::leftRightMove, true, 1.0f));
    } catch (const RetailControlError&) {
        threw = true;
    }
    require(threw, "a driving event without a vehicle throws");
}

// The four times of the attack button, each at its last and first millisecond: the end of combat 5000 ms after the last
// input (0x32d78e, literal 0x32d8ac: blo), a punch up to 500 ms after the last release (0x32d7b6: bls), the stick again 250 ms
// after a shot's release (0x32d836: blo) and a hold of 500 ms (0x32e72e: blo).
void attackTimes()
{
    std::vector<Row> rows;
    trace = &rows;
    const auto run = [](int32_t weapon, uint32_t elapsed, const auto& prepare, const auto& result) {
        Host host;
        host.set(0, weapon);
        RetailEventManager events;
        RetailControlManager manager(host, events);
        manager.combatTimestamp = 1000;
        prepare(host, manager);
        host.time = 1000 + elapsed;
        manager.update();
        return bool(result(host, manager));
    };
    const auto combat = [&](uint32_t elapsed) {
        return run(1, elapsed, [](Host& host, RetailControlManager&) { host.combatMode = true; },
                   [](Host& host, RetailControlManager&) { return host.combatMode; });
    };
    require(combat(4999) && !combat(5000), "combat ends 5000 ms after the last input");
    const auto recent = [&](uint32_t elapsed) {
        return run(0, elapsed, [](Host&, RetailControlManager& manager) { manager.meleeReleaseTime = 1000; },
                   [](Host&, RetailControlManager& manager) { return manager.meleeRecent; });
    };
    require(recent(500) && !recent(501), "a punch is recent up to 500 ms after its release");
    const auto stick = [&](uint32_t elapsed) {
        return run(1, elapsed, [](Host&, RetailControlManager& manager) {
                       manager.attackReleaseTime = 1000;
                       manager.onFoot().stickEnabled = false;
                   }, [](Host&, RetailControlManager& manager) { return manager.onFoot().stickEnabled; });
    };
    require(!stick(249) && stick(250), "the stick works again 250 ms after a shot's release");
    const auto held = [&](uint32_t elapsed) {
        return run(1, elapsed, [](Host&, RetailControlManager& manager) { manager.attackPressTimestamp = 1000; },
                   [](Host&, RetailControlManager& manager) {
                       manager.events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::held, 0));
                       return manager.attackHeldLong;
                   });
    };
    require(!held(499) && held(500), "a hold is long from 500 ms on");
    trace = nullptr;
}

// OG-525: CDrivingControlHandler over an owner other than RetailControlManager (RetailDrivingControls, as the CityRender
// player's): activate 0x32d98d reads the owner's host's player vehicle and attaches to the owner's EventManager; onEvent
// 0x32da91 drops every button under the owner's isLocked and the host's cinematic; buttons 4 / 5 reach
// Vehicle::accelerate / brake on every action, 0 Vehicle::shoot on Pressed / Held, 8 the radio on Released.
struct DrivingOwner final : RetailDrivingControls {
    QuietHost host;
    RetailEventManager events;
    bool locked = false;
    RetailControlHost& drivingHost() override { return host; }
    RetailEventManager& drivingEvents() override { return events; }
    bool isLocked() const override { return locked; }
};

void drivingControlsOwner()
{
    const auto owner = std::make_unique<DrivingOwner>(); // heap fixture (EventManager's group table)
    RetailDrivingControlHandler handler(*owner);
    owner->host.vehicle = 0x20;
    handler.activate();
    require(handler.vehicle == 0x20, "activate stores the owner's player vehicle");
    using Button = RetailVirtualButtonEvent;
    const auto press = [&](int32_t action, int32_t type) {
        owner->host.calls.clear();
        owner->events.raise(Button(action, type));
        return owner->host.calls;
    };
    for (const int32_t action : {Button::pressed, Button::held, Button::released, Button::canceled}) {
        require(press(action, RetailButtonType::accelerate) == std::vector<Row>{{301, 0x20, 1}},
                "button 4 accelerates on action " + std::to_string(action));
        require(press(action, RetailButtonType::brake) == std::vector<Row>{{302, 0x20, 1}},
                "button 5 brakes on action " + std::to_string(action));
    }
    require(press(Button::pressed, RetailButtonType::attack) == std::vector<Row>{{303, 0x20}}, "attack Pressed shoots");
    require(press(Button::held, RetailButtonType::attack) == std::vector<Row>{{303, 0x20}}, "attack Held shoots");
    require(press(Button::released, RetailButtonType::attack).empty(), "attack Released does nothing");
    owner->host.toggled = false;
    require(press(Button::released, RetailButtonType::radioToggle) == std::vector<Row>{{305}, {300, 0x20, 0}},
            "the radio toggle off stops the radio and clears bit 23");
    owner->host.toggled = true;
    require(press(Button::released, RetailButtonType::radioToggle) == std::vector<Row>{{304, uint32_t(-1)}, {300, 0x20, 1}},
            "the radio toggle on plays the radio and sets bit 23");
    require(press(Button::pressed, RetailButtonType::radioToggle).empty(), "the radio toggle acts on Released only");
    owner->locked = true;
    require(press(Button::pressed, RetailButtonType::accelerate).empty(), "the owner's lock drops the pedal");
    owner->locked = false;
    owner->host.cinematic = true;
    require(press(Button::released, RetailButtonType::radioToggle).empty(), "a cinematic drops the radio toggle");
    owner->host.cinematic = false;
    handler.deactivate();
    owner->events.refresh();
    require(press(Button::pressed, RetailButtonType::accelerate).empty(), "deactivate detaches from the owner's events");
}

// ---------------------------------------------------------------- OG-677 RetailControlInput
using ControlOp = RetailControlTouchOp;
using ControlOps = std::vector<RetailControlTouchOp>;

constexpr int32_t steerFinger = RetailControlInput::keyFingerBase, gasFinger = steerFinger + 1, carFinger = steerFinger + 3,
                  attackFinger = steerFinger + 4, backFinger = steerFinger + 6, radioFinger = steerFinger + 7,
                  cameraFinger = RetailControlInput::cameraFingerId, confirmFinger = steerFinger + 9,
                  stationFinger = steerFinger + 10;

RetailControlTarget testButton(int32_t type, float x, float y, uint16_t slot)
{
    RetailControlTarget target;
    target.buttonType = type;
    target.visible = true;
    target.region = {x - 20, y - 20, x + 20, y + 20};
    target.origin = {x, y};
    target.slot = slot;
    return target;
}

RetailControlTarget testStick()
{
    RetailControlTarget stick;
    stick.kind = RetailControlTarget::stick;
    stick.visible = true;
    stick.region = {5, 177, 145, 317};
    stick.origin = {75, 247};
    stick.reach = {42, 42};
    stick.slot = hudAnalogStick;
    return stick;
}

// The keys a step raises, as "W+" (press) and "W-" (release).
std::string raised(const RetailControlInput::Step& step)
{
    std::string text;
    for (const auto& key : step.keyboard) text += std::string(text.empty() ? "" : " ") + char(key.key) + (key.pressed ? '+' : '-');
    return text;
}

RetailControlInput::Frame footFrame()
{
    RetailControlInput::Frame frame;
    frame.targets = {testStick(), testButton(RetailButtonType::car, 300, 40, hudEnterCar),
                     testButton(RetailButtonType::attack, 440, 260, hudAttack)};
    return frame;
}

RetailControlInput::Frame driveFrame()
{
    RetailControlInput::Frame frame;
    frame.handler = RetailControlHandlerKind::driving;
    frame.targets = {testButton(RetailButtonType::accelerate, 420, 220, hudButton52), testStick(),
                     testButton(RetailButtonType::car, 300, 40, hudButton44),
                     testButton(RetailButtonType::attack, 440, 100, hudButton48)};
    return frame;
}

void walkingKeys()
{
    RetailControlInput input;
    auto frame = footFrame();
    // The movement keys are the original's EvKeyboard, raised again in each frame they are down; the arrows are the
    // same four directions.
    input.key('W', true);
    require(raised(input.frame(frame)) == "W+" && raised(input.frame(frame)) == "W+", "W walks in every frame it is down");
    input.key(0x27, true); // the right arrow
    require(raised(input.frame(frame)) == "W+ D+", "the arrow is D");
    input.key('W', false);
    require(raised(input.frame(frame)) == "W- D+", "W let go");
    // Held with its letter key: one of the two let go changes nothing.
    input.key('D', true);
    input.key(0x27, false);
    require(raised(input.frame(frame)) == "D+", "D still held");
    // A lock: the handler drops events, so its movementKeys are cleared once and nothing is raised.
    frame.play = false;
    auto step = input.frame(frame);
    require(step.clearMovement && step.keyboard.empty(), "a lock clears the movement keys");
    step = input.frame(frame);
    require(!step.clearMovement && step.keyboard.empty(), "a lock clears them once");
    // The key still held afterwards goes on; one let go under the lock gets its release then.
    frame.play = true;
    require(raised(input.frame(frame)) == "D+", "a held key goes on after the lock");
    frame.play = false;
    input.frame(frame);
    input.key('D', false);
    input.frame(frame);
    frame.play = true;
    require(raised(input.frame(frame)) == "D-", "a release under the lock arrives after it");
    require(raised(input.frame(frame)).empty(), "one release");
    // Into a car with W held: the walk ends, the gas starts, with no new press; and back.
    input.key('W', true);
    input.frame(frame);
    auto car = driveFrame();
    step = input.frame(car);
    require(step.clearMovement && step.keyboard.empty() && step.touches == ControlOps{{ControlOp::began, gasFinger, 420, 220}},
            "W is the gas in the car");
    step = input.frame(frame);
    require(raised(step) == "W+" && step.touches == ControlOps{{ControlOp::ended, gasFinger, 420, 220}}, "W walks after the car");
    // Focus loss lets every key go; Windows sends no WM_KEYUP for them.
    input.releaseAll();
    require(raised(input.frame(frame)) == "W-" && raised(input.frame(frame)).empty(), "focus loss lets W go");
    // A tap between two frames is seen as a press and a release.
    input.key('S', true);
    input.key('S', false);
    require(raised(input.frame(frame)) == "S+" && raised(input.frame(frame)) == "S-", "a tap between two frames");
}

void attackKey()
{
    RetailControlInput input;
    auto frame = footFrame();
    input.key('F', true);
    require(raised(input.frame(frame)) == "F+" && raised(input.frame(frame)) == "F+", "F attacks while it is held");
    input.key('F', false);
    require(raised(input.frame(frame)) == "F-" && raised(input.frame(frame)).empty(), "F let go");
    // Let go under a lock: the handler hears it afterwards. Held through the lock: that press is over.
    input.key('F', true);
    input.frame(frame);
    frame.play = false;
    input.frame(frame);
    frame.play = true;
    require(raised(input.frame(frame)) == "F-" && raised(input.frame(frame)).empty(), "a lock ends the attack");
    input.key('F', false);
    input.frame(frame);
    // No press through a lock: one made under it is not an attack after it.
    frame.play = false;
    input.key('F', true);
    input.frame(frame);
    frame.play = true;
    require(raised(input.frame(frame)).empty(), "a press under a lock is no attack");
    input.key('F', false);
    input.frame(frame);
    // With the rifle or the camera in hand the original opens the sight from the button only.
    frame.sightWeapon = true;
    input.key('F', true);
    auto step = input.frame(frame);
    require(step.keyboard.empty() && step.touches == ControlOps{{ControlOp::began, attackFinger, 440, 260}}, "F opens the sight");
    input.key('F', false);
    require(input.frame(frame).touches == ControlOps{{ControlOp::ended, attackFinger, 440, 260}}, "the sight's button let go");
    // Out of a run: the run ends first, by the key's release or the stick's, and the button is pressed a frame later (two
    // frames for the stick, which raises its release late). The direction still held is the sight's then, and the walk
    // goes on after it.
    input.key('W', true);
    require(raised(input.frame(frame)) == "W+", "a run with the rifle");
    input.key('F', true);
    step = input.frame(frame);
    require(raised(step) == "W-" && step.touches.empty(), "the run ends before the sight");
    step = input.frame(frame);
    require(step.keyboard.empty() && step.touches == ControlOps{{ControlOp::began, attackFinger, 440, 260}}, "then the sight opens");
    input.key('F', false);
    input.key('W', false);
    input.frame(frame);
    RetailControlInput stick;
    RetailControlInput::Gamepad state;
    state.leftY = 1;
    stick.gamepad(state);
    stick.frame(frame);
    state.buttons = 0x8000;
    stick.gamepad(state);
    require(stick.frame(frame).touches == ControlOps{{ControlOp::ended, steerFinger, 75, 247}}, "the stick's run ends before the sight");
    require(stick.frame(frame).touches.empty(), "the stick raises its release first");
    require(stick.frame(frame).touches == ControlOps{{ControlOp::began, attackFinger, 440, 260}}, "then the pad opens the sight");
    // A walk that something else cut off for a sight ends after it.
    RetailControlInput cut;
    cut.key('W', true);
    cut.frame(frame);
    RetailControlInput::Frame sniping;
    sniping.handler = RetailControlHandlerKind::sniper;
    require(cut.frame(sniping).clearMovement, "a sight clears the movement keys");
    cut.key('W', false);
    cut.frame(sniping);
    require(raised(cut.frame(frame)) == "W-" && raised(cut.frame(frame)).empty(), "the walk ends after the sight");
    // A walk that ended under the lock of getting into a car: the player stands when he gets out again.
    RetailControlInput seat;
    state = {};
    state.leftY = 1;
    seat.gamepad(state);
    seat.frame(frame);
    frame.play = false;
    seat.frame(frame);
    seat.gamepad({});
    seat.frame(driveFrame());
    frame.play = true;
    require(raised(seat.frame(frame)) == "W-" && raised(seat.frame(frame)).empty(), "the walk ends after the car");
    // In a car it is the button too.
    auto car = driveFrame();
    input.key('F', true);
    step = input.frame(car);
    require(step.keyboard.empty() && step.touches == ControlOps{{ControlOp::began, attackFinger, 440, 100}}, "F fires from the car");
}

void sightKeysAndBack()
{
    RetailControlInput input;
    RetailControlInput::Frame frame;
    frame.handler = RetailControlHandlerKind::sniper;
    frame.targets = {testButton(RetailButtonType::exitSight, 30, 30, hudButton120),
                     testButton(RetailButtonType::attack, 440, 260, hudButton124)};
    // One step for each WM_KEYDOWN, the key repeat included, as the original's Windows build had it.
    input.key('Q', true);
    input.key('Q', true);
    require(raised(input.frame(frame)) == "Q+ Q+" && raised(input.frame(frame)).empty(), "Q zooms once for each repeat");
    input.key('Q', false);
    input.frame(frame);
    // Every way out is a finger on the exit button, once for a press however long it is held.
    for (const uint32_t key : {0x1bu, uint32_t('X')}) {
        input.key(key, true);
        require(input.frame(frame).touches == ControlOps{{ControlOp::began, backFinger, 30, 30}}, "the exit button");
        require(input.frame(frame).touches.empty(), "a held press stays down");
        input.key(key, false);
        require(input.frame(frame).touches == ControlOps{{ControlOp::ended, backFinger, 30, 30}}, "the exit button let go");
    }
    // The skip button takes the back key in a cinematic, when the game takes nothing else.
    frame = footFrame();
    frame.play = false;
    frame.targets.push_back(testButton(RetailButtonType::skip, 500, 20, 0));
    input.key(0x1b, true);
    require(input.frame(frame).touches == ControlOps{{ControlOp::began, backFinger, 500, 20}}, "Esc skips a cinematic");
    frame.targets.back().visible = false;
    require(input.frame(frame).touches == ControlOps{{ControlOp::ended, backFinger, 500, 20}}, "the hidden button lifts the finger");
    frame.targets.back().visible = true;
    require(input.frame(frame).touches.empty(), "the next cinematic's button needs a new press");
}

void buttonFingers()
{
    RetailControlInput input;
    auto frame = footFrame();
    input.key('E', true);
    require(input.frame(frame).touches == ControlOps{{ControlOp::began, carFinger, 300, 40}}, "E lands on the car button");
    // The button of the next HUD is not pressed by the key that is still down.
    auto car = driveFrame();
    require(input.frame(car).touches == ControlOps{{ControlOp::ended, carFinger, 300, 40}}, "another button lifts the finger");
    require(input.frame(car).touches.empty(), "a held E does not leave the car again");
    input.key('E', false);
    input.frame(car);
    // Pressed twice between two frames: two presses, each with the frame without a finger that Released needs.
    input.key('E', true);
    input.key('E', false);
    input.key('E', true);
    input.key('E', false);
    std::string kinds;
    for (int i = 0; i < 6; ++i)
        for (const auto& op : input.frame(car).touches) kinds += op.kind == ControlOp::began ? '+' : '-';
    require(kinds == "+-+-", "two quick presses");
    // A press under a lock is not kept for later.
    car.play = false;
    input.key('E', true);
    require(input.frame(car).touches.empty(), "no press under a lock");
    car.play = true;
    require(input.frame(car).touches.empty(), "no press through a lock");
    input.key('E', false);
    input.frame(car);
    // Focus loss under a finger: it slides off, so the button is canceled and not released.
    input.key('E', true);
    input.frame(car);
    input.releaseAll();
    require(input.frame(car).touches == ControlOps{{ControlOp::moved, carFinger, -1, -1}}, "focus loss slides the finger off");
    require(input.frame(car).touches == ControlOps{{ControlOp::ended, carFinger, -1, -1}}, "then it lifts");
    require(input.frame(car).touches.empty(), "and stays up");
    // The lock button has no HUD element.
    input.key('Q', true);
    const auto step = input.frame(frame);
    require(step.buttons.size() == 1 && step.buttons[0].buttonType == RetailButtonType::lock &&
                step.buttons[0].action == RetailVirtualButtonEvent::pressed && input.frame(frame).buttons.empty(),
            "Q raises the lock button once");
}

void drivingFingers()
{
    // A pedal gets a still finger; the stick lands, then deflects; a hidden target lifts the finger.
    RetailControlInput input;
    auto frame = driveFrame();
    input.key('W', true);
    input.key('D', true);
    require(input.frame(frame).touches ==
                ControlOps{{ControlOp::began, steerFinger, 75, 247}, {ControlOp::began, gasFinger, 420, 220}},
            "keys land fingers");
    require(input.frame(frame).touches == ControlOps{{ControlOp::moved, steerFinger, 117, 247}}, "D deflects the stick");
    input.key('D', false);
    input.key('A', true);
    require(input.frame(frame).touches == ControlOps{{ControlOp::moved, steerFinger, 33, 247}}, "A deflects left");
    // The game cleared the touch screen (TouchScreenBase::clear): the held keys land again.
    frame.fingerDown = [](int32_t) { return false; };
    require(input.frame(frame).touches ==
                ControlOps{{ControlOp::began, steerFinger, 75, 247}, {ControlOp::began, gasFinger, 420, 220}},
            "held keys land again on a cleared screen");
    frame.fingerDown = nullptr;
    frame.targets[0].visible = false;
    input.key('A', false);
    require(input.frame(frame).touches ==
                ControlOps{{ControlOp::ended, steerFinger, 75, 247}, {ControlOp::ended, gasFinger, 420, 220}},
            "release and hidden target lift");
    // Steering by the accelerometer: readings from the first steer until the camera is level again, then none.
    RetailControlInput tilt;
    frame = driveFrame();
    frame.tiltSteering = true;
    require(!tilt.frame(frame).tilt, "no reading before the first steer");
    tilt.key('A', true);
    auto step = tilt.frame(frame);
    require(step.tilt == -1.f && step.touches.empty(), "A tilts left and needs no finger");
    // Let go under a lock: the steering is set straight afterwards.
    frame.play = false;
    tilt.key('A', false);
    require(!tilt.frame(frame).tilt, "a lock takes no reading");
    frame.play = true;
    int readings = 0;
    for (int i = 0; i < 100; ++i)
        if (const auto value = tilt.frame(frame).tilt) {
            require(*value == 0.f, "straight after the lock");
            ++readings;
        }
    require(readings > 30 && readings < 100, "the readings end");
}

void padControls()
{
    // Diagonal on foot: the first move is one pixel on the dominant axis.
    RetailControlInput pad;
    RetailControlInput::Gamepad state;
    state.leftX = 0.5f;
    state.leftY = 0.75f;
    pad.gamepad(state);
    auto walk = footFrame();
    require(pad.frame(walk).touches == ControlOps{{ControlOp::began, steerFinger, 75, 247}}, "pad lands");
    require(pad.frame(walk).touches == ControlOps{{ControlOp::moved, steerFinger, 75, 246}}, "pad nudges");
    require(pad.frame(walk).touches == ControlOps{{ControlOp::moved, steerFinger, 96, 216}}, "pad deflects");
    // A lock lifts the finger and the handler drops the stick's release. With the stick let go by then, a key release
    // stops the walk.
    walk.play = false;
    require(pad.frame(walk).touches == ControlOps{{ControlOp::ended, steerFinger, 96, 216}}, "a lock lifts the stick's finger");
    pad.gamepad({});
    pad.frame(walk);
    walk.play = true;
    require(raised(pad.frame(walk)) == "W-" && raised(pad.frame(walk)).empty(), "the walk stops after the lock");
    // Driving, the left stick is the wheel's finger, to the side it is pushed to.
    {
        RetailControlInput wheel;
        const auto car = driveFrame();
        for (const float side : {0.5f, -0.5f}) {
            RetailControlInput::Gamepad push;
            push.leftX = side;
            wheel.gamepad(push);
            int32_t x = 0;
            for (int i = 0; i < 4; ++i)
                for (const auto& op : wheel.frame(car).touches)
                    if (op.kind == ControlOp::moved && op.externalId == steerFinger) x = op.x;
            require(x == 75 + int32_t(42 * side), "OG-746: half the stick is half the wheel's reach to its own side");
        }
    }
    // The trigger is analog on the vertical slide.
    auto drive = driveFrame();
    RetailControlTarget slide;
    slide.kind = RetailControlTarget::slideVertical;
    slide.visible = true;
    slide.origin = {500, 200};
    slide.reach = {60, 40};
    slide.slot = hudSlide80;
    drive.targets[0] = slide;
    state = {};
    state.rightTrigger = 0.5f;
    pad.gamepad(state);
    pad.frame(drive);
    const auto half = pad.frame(drive).touches;
    require(half.size() == 1 && half[0].kind == ControlOp::moved && half[0].y == 170, "half a trigger is half the slide up");
    state.rightTrigger = 0;
    state.leftTrigger = 1;
    pad.gamepad(state);
    pad.frame(drive);
    const auto full = pad.frame(drive).touches;
    require(full.size() == 1 && full[0].kind == ControlOp::moved && full[0].y == 240, "a full trigger brakes to the slide's end");
    // Buttons: a press for as long as it is held; the pad's A is E.
    RetailControlInput buttons;
    walk = footFrame();
    state = {};
    state.buttons = 0x1000;
    buttons.gamepad(state);
    require(buttons.frame(walk).touches == ControlOps{{ControlOp::began, carFinger, 300, 40}}, "A lands on the car button");
    buttons.gamepad(state);
    require(buttons.frame(walk).touches.empty(), "A held");
    // The keyboard's E beside it changes nothing until both are up: one finger for one button.
    buttons.key('E', true);
    buttons.gamepad({});
    require(buttons.frame(walk).touches.empty(), "E goes on for A");
    buttons.key('E', false);
    require(buttons.frame(walk).touches == ControlOps{{ControlOp::ended, carFinger, 300, 40}}, "both up");
}

void cameraAndRadio()
{
    RetailControlInput pad;
    RetailControlInput::Gamepad state;
    state.rightX = 1;
    pad.gamepad(state);
    auto frame = footFrame();
    frame.screen = {569, 320};
    frame.elapsedMs = 1000.0 / 60; // four pixels a frame at 60 frames a second, eight at 30
    require(pad.frame(frame).touches == ControlOps{{ControlOp::began, cameraFinger, 284, 160}}, "the camera finger lands");
    require(pad.frame(frame).touches == ControlOps{{ControlOp::moved, cameraFinger, 288, 160}}, "60 frames a second");
    frame.elapsedMs = 1000.0 / 30;
    require(pad.frame(frame).touches == ControlOps{{ControlOp::moved, cameraFinger, 296, 160}}, "30 frames a second");
    pad.gamepad({});
    require(pad.frame(frame).touches == ControlOps{{ControlOp::ended, cameraFinger, 296, 160}}, "the stick let go");
    // The stick's click is the camera's double tap.
    state = {};
    state.buttons = 0x0080;
    pad.gamepad(state);
    std::string kinds;
    for (int i = 0; i < 6; ++i)
        for (const auto& op : pad.frame(frame).touches) kinds += op.kind == ControlOp::began ? '+' : op.kind == ControlOp::ended ? '-' : '.';
    require(kinds == "+-+-", "the double tap");
    // A station is a swipe of 20 pixels on the Radio, and the radio toggle a press.
    RetailControlInput keys;
    frame = driveFrame();
    RetailControlTarget radio;
    radio.kind = RetailControlTarget::swipe;
    radio.visible = true;
    radio.origin = {200, 30};
    radio.reach = {20, 0};
    radio.slot = hudRadio;
    frame.targets.push_back(radio);
    frame.targets.push_back(testButton(RetailButtonType::radioToggle, 150, 30, hudRadioToggle));
    keys.key(0xdb, true);
    keys.key(0xdb, false);
    require(keys.frame(frame).touches == ControlOps{{ControlOp::began, stationFinger, 200, 30}}, "the swipe lands");
    require(keys.frame(frame).touches == ControlOps{{ControlOp::moved, stationFinger, 180, 30}}, "[ swipes left");
    require(keys.frame(frame).touches == ControlOps{{ControlOp::ended, stationFinger, 180, 30}}, "the swipe lifts");
    require(keys.frame(frame).touches.empty(), "one swipe");
    keys.key('R', true);
    require(keys.frame(frame).touches == ControlOps{{ControlOp::began, radioFinger, 150, 30}}, "R toggles the radio");

    // OG-705: a long caption is up: the D-pad scrolls its text, and only R is still the radio's.
    RetailControlInput both;
    auto reading = driveFrame();
    reading.targets.push_back(testButton(RetailButtonType::radioToggle, 150, 30, hudRadioToggle));
    reading.captionScrolls = true;
    RetailControlInput::Gamepad scroll;
    scroll.buttons = 1; // XINPUT_GAMEPAD_DPAD_UP
    both.gamepad(scroll);
    require(both.frame(reading).touches.empty(), "D-pad up scrolls the caption and leaves the radio alone");
    both.gamepad({});
    both.frame(reading);
    both.key('R', true);
    require(both.frame(reading).touches == ControlOps{{ControlOp::began, radioFinger, 150, 30}}, "R is the radio's all the same");
    RetailControlInput without;
    reading.captionScrolls = false;
    without.gamepad(scroll);
    require(without.frame(reading).touches == ControlOps{{ControlOp::began, radioFinger, 150, 30}}, "D-pad up is the radio's without it");
}

void confirmKey()
{
    RetailControlInput input;
    auto frame = footFrame();
    require(!input.confirming(), "nothing to confirm");
    input.key(0x0d, true);
    require(input.confirming(), "Enter asks for the point");
    frame.play = false;
    frame.confirm = std::array<int16_t, 2>{250, 90};
    require(input.frame(frame).touches == ControlOps{{ControlOp::began, confirmFinger, 250, 90}}, "Enter touches the caption's button");
    // Three frames down, however short or long the press is.
    require(input.frame(frame).touches.empty() && input.frame(frame).touches.empty(), "the confirm finger stays");
    require(input.frame(frame).touches == ControlOps{{ControlOp::ended, confirmFinger, 250, 90}}, "the confirm finger lifts");
    require(input.frame(frame).touches.empty(), "a held Enter confirms once");
    input.key(0x0d, false);
    // With nothing to confirm the key does nothing, and gamepad A is the car button.
    frame = footFrame();
    input.key(0x20, true);
    require(input.frame(frame).touches.empty(), "Space in the game does nothing");
    // Gamepad A pressed for a caption that still slides in does not take the player out of the car.
    RetailControlInput pad;
    RetailControlInput::Gamepad state;
    state.buttons = 0x1000;
    auto car = driveFrame();
    car.captionMoves = true;
    pad.gamepad(state);
    require(pad.frame(car).touches.empty(), "A for a moving caption leaves the car alone");
    car.captionMoves = false;
    require(pad.frame(car).touches.empty(), "a held A does not leave the car after the caption");
    pad.gamepad({});
    pad.frame(car);
    pad.gamepad(state);
    require(pad.frame(car).touches == ControlOps{{ControlOp::began, carFinger, 300, 40}}, "A leaves the car without a caption");
}

void platformMapping()
{
    walkingKeys();
    attackKey();
    sightKeysAndBack();
    buttonFingers();
    drivingFingers();
    padControls();
    cameraAndRadio();
    confirmKey();
    require(retailControlTouchCoordinate(960, 480, 1920) == 240 && retailControlTouchCoordinate(-3, 480, 1920) == -1,
            "client coordinates");
}

// A camera tap through CHudManager's routing keeps the touch point: the release point.
void cameraReleasePoint(const RetailSprite* sprite)
{
    TestScreen screen;
    RetailEventManager events;
    RetailCameraManager camera;
    camera.setTouchScreenInputs(true);
    RetailControlHudScreen hudScreen(screen);
    RetailControlCameraReceiver receiver(camera, screen);
    std::vector<RetailHudElement*> elements;
    std::unique_ptr<RetailVirtualButton> button;
    if (sprite) {
        button = std::make_unique<RetailVirtualButton>(*sprite, 104, 0, true, screen, events);
        button->show();
        elements.push_back(button.get());
    }
    const long slot = screen.id(RetailControlInput::mouseLeftId);
    screen.update(1.0);
    screen.touchBegan(Point2D<short>(300, 120), slot);
    receiver.inputs.realTime = 1000;
    retailHudRouteTouches(elements, hudScreen, &receiver, 33);
    require(camera.isUsed() && camera.touchPoint == std::array<int32_t, 2>{300, 120}, "camera receives the touch");
    // CameraManager::processTouch counts the finger's way on each axis for itself (+4 / +6 of getTouchDisplacement).
    screen.touchMoved(Point2D<short>(302, 119), slot);
    receiver.inputs.realTime = 1050;
    retailHudRouteTouches(elements, hudScreen, &receiver, 33);
    require(camera.dragX == 2 && camera.dragY == 1, "OG-746: the camera did not get the finger's way across and down: " +
                                                        std::to_string(camera.dragX) + ", " + std::to_string(camera.dragY));
    screen.touchMoved(Point2D<short>(300, 120), slot);
    retailHudRouteTouches(elements, hudScreen, &receiver, 33);
    screen.touchEnded(Point2D<short>(301, 121), slot);
    receiver.inputs.realTime = 1100;
    retailHudRouteTouches(elements, hudScreen, &receiver, 33);
    require(receiver.lastRelease == RetailCameraReleaseAction::tap, "a short still touch is a tap");
    require(receiver.releasePoint.x == 300 && receiver.releasePoint.y == 120, "the release point is the last touch point");
    if (sprite) {
        // A touch in the attack button goes to the button, not the camera.
        const long second = screen.id(5);
        const auto& r = button->touchRegion;
        screen.touchBegan(Point2D<short>(short((r[0] + r[2]) / 2), short((r[1] + r[3]) / 2)), second);
        receiver.lastRelease.reset();
        retailHudRouteTouches(elements, hudScreen, &receiver, 33);
        require(button->isUsed() && !camera.isUsed(), "a button touch is not a camera touch");
    }
}

// OG-309: RetailControlHudInput raises EvVirtualButton on its event manager; its SoundManager reads throw.
void controlHudInput()
{
    TestScreen screen;
    RetailEventManager events;
    Recorder recorder;
    events.attach(RetailControlEventId::virtualButton, &recorder);
    RetailControlHudInput input(screen, events);
    std::vector<Row> got;
    trace = &got;
    input.raiseVirtualButton(RetailVirtualButtonEvent::released, RetailButtonType::skip);
    trace = nullptr;
    require(got == std::vector<Row>{{100, 13, 2, 18}}, "RetailControlHudInput raises EvVirtualButton(Released, skip)");
    const auto requireThrows = [](const std::function<void()>& call, const std::string& name) {
        bool threw = false;
        try {
            call();
        } catch (const RetailControlError&) {
            threw = true;
        }
        require(threw, name + " throws without a SoundManager");
    };
    requireThrows([&] { (void)input.soundFlags(); }, "soundFlags");
    requireThrows([&] { (void)input.radioStation(); }, "radioStation");
    requireThrows([&] { input.lastRadioStation(); }, "lastRadioStation");
    requireThrows([&] { input.nextRadioStation(); }, "nextRadioStation");
}

// OG-328: each draw2d against the original-execution rows (CHudManager's constructor arguments).
void originalDraws(const RetailSprite& sprite)
{
    TestScreen screen;
    RetailEventManager events;
    RetailAnalogStick stick(sprite, 0, 1, screen, events);
    RetailWheel wheel(sprite, 115, screen, events);
    RetailSlideControl slide80(sprite, 100, 101, RetailSlideControl::vertical, screen, events);
    RetailSlideControl slide84(sprite, 102, 103, RetailSlideControl::horizontal, screen, events);
    int32_t paints = 0;
    for (const auto& row : controlDraws) {
        const uint32_t kind = row.at(0);
        RetailHudElement* element = kind == 0 ? static_cast<RetailHudElement*>(&stick)
                                    : kind == 1 ? static_cast<RetailHudElement*>(&wheel)
                                    : kind == 2 ? static_cast<RetailHudElement*>(&slide80)
                                                : static_cast<RetailHudElement*>(&slide84);
        element->flags = row.at(1);
        element->blinkTimer = int32_t(row.at(2));
        RetailHudDrawList got;
        if (kind == 0) {
            stick.handleX = real(row.at(3));
            stick.handleY = real(row.at(4));
            stick.draw2d(got);
        } else if (kind == 1) {
            wheel.positiveDirection = row.at(3) != 0;
            wheel.displacement = real(row.at(4));
            wheel.draw2d(sprite, got);
        } else {
            auto& slide = kind == 2 ? slide80 : slide84;
            slide.knobX = real(row.at(3));
            slide.knobY = real(row.at(4));
            slide.draw2d(got);
        }
        // Wheel::draw2d's video driver read (Application +0x24 vt+0x18) happens on its used path only.
        const bool wheelUsed = kind == 1 && (row.at(1) & 3u) == 3u;
        require(row.at(5) == (wheelUsed ? 1u : 0u), "the original's video driver read is Wheel's used path");
        RetailHudDrawList expected;
        size_t at = 7;
        for (uint32_t i = 0; i < row.at(6); ++i) {
            RetailHudCommand command;
            command.frame = int32_t(row.at(at));
            command.x = int32_t(row.at(at + 1));
            command.y = int32_t(row.at(at + 2));
            command.flags = int32_t(row.at(at + 3));
            command.tinted = row.at(at + 4) != 0;
            for (size_t c = 0; c < 4; ++c) command.color[c] = row.at(at + 5 + c);
            command.transformed = row.at(at + 9) != 0;
            for (size_t m = 0; m < 16; ++m) command.transform[m] = real(row.at(at + 10 + m));
            expected.push_back(command);
            at += 26;
        }
        require(at == row.size(), "draw row length");
        std::ostringstream name;
        name << "draw2d row: kind " << kind << " flags " << row.at(1) << " timer " << row.at(2) << " a " << row.at(3)
             << " b " << row.at(4);
        require(got == expected, name.str());
        paints += int32_t(expected.size());
    }
    std::cout << "Original control draws matched: " << controlDraws.size() << " rows, " << paints << " paints.\n";
}

// OG-328: RetailHud's AnalogStick / Wheel / SlideControl slots bound to the control objects.
void hudControlSlots(const RetailSprite& sprite)
{
    TestScreen screen;
    RetailEventManager events;
    RetailAnalogStick stick(sprite, 0, 1, screen, events);
    RetailWheel wheel(sprite, 115, screen, events);
    RetailSlideControl slide80(sprite, 100, 101, RetailSlideControl::vertical, screen, events);
    RetailSlideControl slide84(sprite, 102, 103, RetailSlideControl::horizontal, screen, events);
    RetailControlHudDrawables drawables(stick, wheel, slide80, slide84);
    const std::array<uint16_t, 4> slots{hudAnalogStick, hudWheel, hudSlide80, hudSlide84};
    require(drawables.controlElement(hudCash) == nullptr, "RetailControlHudDrawables holds only the four slots");
    bool threw = false;
    try {
        RetailHudDrawList ignored;
        drawables.draw2d(hudCash, sprite, ignored);
    } catch (const RetailControlError&) {
        threw = true;
    }
    require(threw, "RetailControlHudDrawables::draw2d refuses another slot");

    // Radio::show 0x32a661 (the driving HUD) reads the SoundManager and Cash::draw2d the StringManager: the
    // OG-141b oracle input, the same for both HUDs.
    RetailHudOracleInput sound;
    RetailHud unbound(sprite), bound(sprite);
    unbound.bindInput(&sound);
    bound.bindInput(&sound);
    bound.bindControls(&drawables);
    for (const auto slot : slots) require(bound.component(slot) == drawables.controlElement(slot), "bound component");
    require(unbound.component(hudAnalogStick) == nullptr, "unbound AnalogStick component");
    const auto compare = [&](const char* step) {
        const RetailHud::Frame frame;
        const auto external = unbound.draw(frame);
        RetailHudDrawList expected;
        for (const auto& command : external) {
            if (command.op == RetailHudCommand::Op::external &&
                std::find(slots.begin(), slots.end(), command.component) != slots.end())
                drawables.draw2d(command.component, sprite, expected);
            else
                expected.push_back(command);
        }
        require(bound.draw(frame) == expected, std::string("bound HUD draw list: ") + step);
        for (const auto slot : slots)
            require(bound.componentVisible(slot) == unbound.componentVisible(slot) &&
                        bound.componentVisible(slot) == drawables.controlElement(slot)->isVisible(),
                    std::string("bound control visibility: ") + step);
    };
    compare("constructed");
    unbound.show();
    bound.show();
    require(stick.isVisible(), "CWalkingHud::show shows the bound AnalogStick");
    compare("walking shown");
    unbound.driving();
    bound.driving();
    wheel.flags |= 2u;  // a turned wheel draws rotated while visible
    wheel.displacement = 0.5f;
    compare("driving shown");
    {
        // OG-337: against the application's ASprite statics. Every paint before the used Wheel runs under
        // Application::Init's (-0.375, -0.375, 0) translation; Wheel::draw2d paints under its own rotation and
        // stores the identity (0x32ce92..0x32ceb6), so the paints after it and the statics are the identity. The
        // driving HUD of this session leaves the Wheel hidden: it is shown here (flags 1) for the pass, then restored.
        const auto savedWheelFlags = wheel.flags;
        wheel.flags |= 3u;
        const RetailHud::Frame frame;
        const auto plain = bound.draw(frame);
        RetailHudDrawList own;
        drawables.draw2d(hudWheel, sprite, own);
        require(own.size() == 1 && own[0].transformed && (wheel.flags & 3u) == 3u, "the used Wheel paints rotated");
        const auto at = std::find(plain.begin(), plain.end(), own[0]);
        require(at != plain.end() && std::find(at + 1, plain.end(), own[0]) == plain.end(), "one Wheel paint");
        const auto wheelIndex = static_cast<std::size_t>(at - plain.begin());
        RetailSpriteGlobals globals;
        globals.applicationInit();
        const auto initTransform = globals.transform;
        const auto moved = bound.draw(frame, globals);
        require(moved.size() == plain.size(), "draw(frame, statics) command count");
        std::size_t inherited = 0;
        for (std::size_t i = 0; i < plain.size(); ++i) {
            auto expected = plain[i];
            if (i < wheelIndex && expected.op == RetailHudCommand::Op::paintFrame) {
                expected.transformed = true;
                expected.transform = initTransform;
                ++inherited;
            }
            require(moved[i] == expected, "draw(frame, statics) command " + std::to_string(i));
        }
        std::size_t after = 0;
        for (std::size_t i = wheelIndex + 1; i < plain.size(); ++i)
            after += plain[i].op == RetailHudCommand::Op::paintFrame && !plain[i].transformed;
        require(inherited + after > 0, "paints around the Wheel");
        std::cout << "Wheel::draw2d under the application's statics: " << inherited
                  << " paints before it carry Init's translation, " << after << " after it the identity.\n";
        require(globals.isIdentity() && globals.definitelyIdentity, "Wheel::draw2d stores the identity");
        // The next frame starts from the identity: draw(frame, statics) is draw(frame).
        require(bound.draw(frame, globals) == plain, "after Wheel::draw2d the statics are the identity");
        RetailSpriteGlobals tinted;
        tinted.color = std::array<uint32_t, 4>{1, 2, 3, 4};
        threw = false;
        try {
            (void)bound.draw(frame, tinted);
        } catch (const std::logic_error&) {
            threw = true;
        }
        require(threw, "a set s_global_color is refused");
        wheel.flags = savedWheelFlags;
    }
    threw = false;
    try {
        bound.bindControls(&drawables);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "binding a visible HUD throws");
    // CHudManager::hide 0x323d68 resets every resetElement through vt+0x20: AnalogStick::reset 0x326431 and
    // SlideControl::reset 0x32b1dd keep the blink timer (+0x34) and clear their own state; the Wheel has no
    // override (HudElement::reset 0x325e29 clears the timer).
    stick.blinkTimer = slide80.blinkTimer = wheel.blinkTimer = 0x123;
    stick.amount = 0.5f;
    stick.handleX = 3.0f;
    slide80.knobY = -2.0f;
    unbound.hide();
    bound.hide();
    require(stick.blinkTimer == 0x123 && stick.amount == 0.0f && stick.handleX == 0.0f && !stick.isUsed(),
            "CHudManager::hide runs AnalogStick::reset");
    require(slide80.blinkTimer == 0x123 && slide80.knobY == 0.0f, "CHudManager::hide runs SlideControl::reset");
    require(wheel.blinkTimer == 0 && !wheel.isUsed(), "CHudManager::hide runs HudElement::reset on the Wheel");
    compare("hidden");
}

RetailSprite loadSprite(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        nativeHandlers();
        attackTimes();
        drivingControlsOwner();
        platformMapping();
        cameraReleasePoint(nullptr);
        controlHudInput();
        std::cout << "Control handler, platform mapping and camera routing checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            originalScenarios(sprite);
            cameraReleasePoint(&sprite);
            originalDraws(sprite);
            hudControlSlots(sprite);
            std::cout << "Original control checks passed (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
