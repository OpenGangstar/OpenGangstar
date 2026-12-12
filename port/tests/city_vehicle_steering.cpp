// OG-421: left and right while driving on the default (switch-off) CityRender path.
//
// The real Win32TouchInput turns a held key or the gamepad left stick into the movement() vector that
// vulkan.cpp hands to CityPlayback::drive. The car must turn towards the side of the screen the control
// names, as the chase camera (cityCameraMatrix, CMatrix4::buildCameraLookAtMatrix 0x2563f5) renders it:
// screen right is cross(forward, +Z). In the original, D / Right / a stick or wheel deflected right raise
// EvLeftRightStickMove / EvWheelTurn with +8 positive = 1 (Wheel::processTouch 0x32cfcd: x - firstX > 0),
// Vehicle::turn 0x307d61 stores it at +336, and Vehicle::UpdatePhysic 0x30d6c9 multiplies the turn by
// +1.0 (0x30e3a4) for it, -1.0 (0x30f468) otherwise, and calls b2Body::SetXForm(pivot, atan2(R.col1.y,
// R.col1.x) - turn) (0x30e0bc..0x30e10a): a right control turns the body clockwise seen from +Z, towards
// cross(forward, +Z).
//
// Reversing (OG-421 review): CDrivingControlHandler::onEvent passes the event straight to Vehicle::turn
// (0x32db4a..0x32db50), the sign comes only from +336, and the speed factor reads +976 = sqrt(...) (Vehicle::Update
// 0x313f9e..0x31403c), never negative. So a right control turns the nose towards screen right in reverse too.
#include "city_view.h"
#include "win32_touch.h"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

CityTerrain flatTerrain()
{
    CityTerrain terrain;
    terrain.ground = {
        {{{-20000, -20000, 0}, {20000, -20000, 0}, {20000, 20000, 0}}},
        {{{-20000, -20000, 0}, {20000, 20000, 0}, {-20000, 20000, 0}}}
    };
    return terrain;
}

// Holds a control for one second of 50 ms frames in a car already moving (forward, or backward when reverse)
// under the chase camera and returns the side the car's nose turned to as the camera saw it: +1 right, -1 left.
float steer(float carYaw, const std::function<void(Win32TouchInput&)>& hold, const char* control, bool reverse)
{
    CityOpening world;
    world.durationMs = 1000;
    world.followCameraMs = 0;
    world.checkpoint.emplace();
    world.vehicleActor = 0;
    const CityCamera shot{{0, 450, 150}, {0, 0, 0}, 2000, 60, 1};
    world.cameras.push_back({shot, shot, 0, 0});
    CityActor car{};
    car.scale = {1, 1, 1};
    car.rotationDegrees = {0, 0, carYaw};
    car.vehicleCamera = CityVehicleCamera{450, 200, 0, 0, 450};
    world.actors.push_back(car);
    CityActor actor{};
    actor.name = "Player";
    actor.scale = {1, 1, 1};
    world.actors.push_back(actor);
    const auto terrain = flatTerrain();
    CityPlayback playback;
    CityCameraWorld camera;
    const CityCameraScene scene{world, terrain, playback};
    playback.elapsedMs = world.durationMs;
    playback.player = CityPlayerPose{{100, 0, 0}, 0};
    playback.timeAfterCheckpointMs = 0;
    cityCameraLoad(camera, scene, false);
    CityCameraTimeline timeline;
    timeline.advance(camera, scene, &world.cameras, world.cameras, world.followCameraMs, 0, playback.elapsedMs);
    cityCameraUpdate(camera, scene, 16);
    playback.drive(world, terrain, {}, 0, true);
    require(playback.vehicle && playback.vehicle->occupied, std::string(control) + ": the fixture did not enter its car.");
    cityCameraEnterMode(camera, scene, 2, CityCameraWorld::vehicle, 0.1f, 0);
    for (int i = 0; i < 30; ++i) {
        playback.advance(world, 50, false);
        playback.drive(world, terrain, {0, reverse ? -1.f : 1.f}, 50, false);
        cityCameraUpdate(camera, scene, 50);
    }
    require(reverse ? playback.vehicle->speed < -320 : playback.vehicle->speed > 320,
            std::string(control) + ": the car did not reach steering speed.");
    // The chase camera's rendered axes before the turn.
    const auto matrix = cityCameraMatrix(camera.manager.node, 1.5f);
    const auto screen = [&](size_t row, const std::array<float, 3>& d) {
        return matrix[row][0] * d[0] + matrix[row][1] * d[1] + matrix[row][2] * d[2];
    };
    const auto start = playback.vehicle->position;
    {
        Win32TouchInput input(480, 320);
        hold(input);
        const auto movement = input.movement(true);
        require(movement[0] != 0 && (reverse ? movement[1] < 0 : movement[1] > 0), std::string(control) + ": the control gave no steering input.");
        std::array<float, 3> previous = start;
        for (int i = 0; i < 20; ++i) {
            previous = playback.vehicle->position;
            playback.advance(world, 50, false);
            playback.drive(world, terrain, input.movement(true), 50, false);
            cityCameraUpdate(camera, scene, 50);
        }
        const auto& end = playback.vehicle->position;
        const std::array<float, 3> heading{end[0] - previous[0], end[1] - previous[1], end[2] - previous[2]};
        const std::array<float, 3> travel{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
        require(reverse ? screen(3, travel) < 0 : screen(3, travel) > 0,
                std::string(control) + ": the car did not keep its direction of travel relative to the camera.");
        // The nose is the travel direction forward and its opposite in reverse.
        const auto side = reverse ? -screen(0, heading) : screen(0, heading);
        require(std::abs(side) > 0.1f * std::hypot(heading[0], heading[1]),
                std::string(control) + ": the car did not turn.");
        // The steered wheels lean the same way (city_view rotates a steering wheel counter-clockwise seen from
        // +Z by a positive CityVehiclePose::steering).
        require(playback.vehicle->steering * side < 0,
                std::string(control) + ": the steered wheels lean against the turn.");
        return side > 0 ? 1.f : -1.f;
    }
}
}

int main() try {
    const auto key = [](WPARAM code, WPARAM throttle = 'W') {
        return [code, throttle](Win32TouchInput& input) {
            input.message(nullptr, WM_KEYDOWN, throttle, 0);
            input.message(nullptr, WM_KEYDOWN, code, 0);
        };
    };
    const auto stick = [](SHORT x, bool brake = false) {
        return [x, brake](Win32TouchInput& input) {
            XINPUT_GAMEPAD state{};
            state.sThumbLX = x;
            (brake ? state.bLeftTrigger : state.bRightTrigger) = 255;
            input.updateGamepad(state);
        };
    };
    struct Case {
        const char* control;
        std::function<void(Win32TouchInput&)> hold;
        float expected;
        bool reverse = false;
    };
    const Case cases[] = {
        {"D", key('D'), 1.f},
        {"Right", key(VK_RIGHT), 1.f},
        {"A", key('A'), -1.f},
        {"Left", key(VK_LEFT), -1.f},
        {"gamepad left stick right", stick(32767), 1.f},
        {"gamepad left stick left", stick(-32767), -1.f},
        {"D reversing", key('D', 'S'), 1.f, true},
        {"A reversing", key('A', 'S'), -1.f, true},
        {"gamepad left stick right reversing", stick(32767, true), 1.f, true},
        {"gamepad left stick left reversing", stick(-32767, true), -1.f, true},
    };
    for (const float yaw : {0.f, 90.f, 180.f, 270.f, 33.f})
        for (const auto& c : cases)
            require(steer(yaw, c.hold, c.control, c.reverse) == c.expected,
                    std::string(c.control) + " at car yaw " + std::to_string(yaw) + " turned the car " +
                        (c.expected > 0 ? "left" : "right") + " on screen.");
    std::cout << "city vehicle steering: 10 controls (4 reversing) x 5 headings turn towards their screen side\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
