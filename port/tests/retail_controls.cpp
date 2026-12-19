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

void platformMapping()
{
    RetailControlInput input;
    // Original keys per handler, auto-repeat filtered, releases only to the handler that saw the press.
    auto key = input.key('W', true, RetailControlHandlerKind::onFoot);
    require(key && key->key == 'W' && key->pressed, "W press on foot");
    require(!input.key('W', true, RetailControlHandlerKind::onFoot), "W auto-repeat");
    require(!input.key('W', false, RetailControlHandlerKind::driving), "W release after a handler switch");
    require(!input.key('W', true, RetailControlHandlerKind::driving), "W in a car is not a keyboard event");
    require(!input.key('W', false, RetailControlHandlerKind::driving), "W release in a car");
    require(!input.key('E', true, RetailControlHandlerKind::onFoot), "E on foot is a finger, not a key");
    input.key('E', false, RetailControlHandlerKind::onFoot);
    key = input.key('Q', true, RetailControlHandlerKind::sniper);
    require(key && key->key == 'Q', "Q zooms in the sniper handler");
    const auto releases = input.releaseAll();
    require(releases.size() == 1 && releases[0].key == 'Q' && !releases[0].pressed, "focus loss releases Q");

    // Fingers: a button gets a still finger at its centre; a stick lands, steps one pixel,
    // then deflects fully; a hidden target lifts the finger.
    RetailControlTarget accelerate;
    accelerate.kind = RetailControlTarget::button;
    accelerate.buttonType = RetailButtonType::accelerate;
    accelerate.visible = true;
    accelerate.region = {400, 200, 440, 240};
    accelerate.origin = {420, 220};
    RetailControlTarget stick;
    stick.kind = RetailControlTarget::stick;
    stick.visible = true;
    stick.region = {5, 177, 145, 317};
    stick.origin = {75, 247};
    stick.reach = {42, 42};
    RetailControlInput::Frame frame{RetailControlHandlerKind::driving, {accelerate, stick}};
    input.key('W', true, RetailControlHandlerKind::driving);
    input.key('D', true, RetailControlHandlerKind::driving);
    const int32_t accelId = RetailControlInput::keyFingerBase + 1, steerId = RetailControlInput::keyFingerBase;
    auto ops = input.frame(frame);
    require(ops == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::began, steerId, 75, 247},
                                                     {RetailControlTouchOp::began, accelId, 420, 220}},
            "keys land fingers");
    ops = input.frame(frame);
    require(ops == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::moved, steerId, 117, 247}}, "D deflects the stick");
    input.key('D', false, RetailControlHandlerKind::driving);
    input.key('A', true, RetailControlHandlerKind::driving);
    ops = input.frame(frame);
    require(ops == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::moved, steerId, 33, 247}}, "A deflects left");
    frame.targets[0].visible = false;
    input.key('A', false, RetailControlHandlerKind::driving);
    ops = input.frame(frame);
    require(ops == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::ended, steerId, 33, 247},
                                                     {RetailControlTouchOp::ended, accelId, 420, 220}},
            "release and hidden target lift");
    // Gamepad diagonal on foot: the first move is one pixel on the dominant axis.
    RetailControlInput pad;
    RetailControlInput::Gamepad state;
    state.leftX = 0.5f;
    state.leftY = 0.75f;
    pad.gamepad(state);
    RetailControlInput::Frame walk{RetailControlHandlerKind::onFoot, {stick}};
    require(pad.frame(walk) == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::began, steerId, 75, 247}}, "pad lands");
    require(pad.frame(walk) == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::moved, steerId, 75, 246}}, "pad nudges");
    require(pad.frame(walk) == std::vector<RetailControlTouchOp>{{RetailControlTouchOp::moved, steerId, 96, 216}}, "pad deflects");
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
