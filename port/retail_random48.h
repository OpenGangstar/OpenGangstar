#pragma once

#include "retail_random_position.h"
#include "retail_scene_pool.h" // RetailScenePoolTimer (ITimer::getRealTime)

// One instance belongs to the application's shared serial random stream.
// NPC/navigation/other consumers borrow it; copying would fork consumption.
// Construction represents the original libc process default before srand48.
class RetailRandom48 final : public RetailRandomPositionSource {
  public:
    RetailRandom48() = default;
    RetailRandom48(const RetailRandom48&) = delete;
    RetailRandom48& operator=(const RetailRandom48&) = delete;
    // Exact 32-bit ARM long bit pattern, including negative original seed values.
    // Application::Init passes ITimer::getRealTime() unchanged through this ABI.
    void srand48(std::uint32_t seedBits) noexcept;
    std::int32_t lrand48() noexcept override;
    std::uint64_t state() const noexcept { return seed; }

  private:
    std::uint64_t seed = 0x1234abcd330eULL;
};

// OG-345: os::Timer::getRealTime 0x1e0911 (CTimer::getRealTime 0x1deb81), the clock
// Application::Init seeds lrand48 from: gettimeofday's (seconds * 1000 + microseconds / 1000)
// modulo 2^32. The native wall clock is std::chrono::system_clock, whose epoch is the same 1970
// epoch, so the value is the original's (not the session's steady-clock RetailDeviceTimer).
class RetailWallClockTimer final : public RetailScenePoolTimer {
  public:
    std::uint32_t getRealTime() override;
};

// OG-345: an explicitly injected device clock for runs that must be reproducible (the opening
// smokes, tests): getRealTime reads the milliseconds this clock was advanced by, 0 until then.
// Like RetailWorldSessionOwners::deviceClock (OG-335), it replaces the wall clock; it is not a
// hidden seed constant: Application::Init still seeds from the device clock's getRealTime.
class RetailSimulatedClock final : public RetailScenePoolTimer {
  public:
    std::uint32_t getRealTime() override { return now; }
    void advance(std::uint32_t milliseconds) { now += milliseconds; }

  private:
    std::uint32_t now = 0;
};

// OG-345: Application::Init 0x2d56da..0x2d56ea on the process's one lrand48 stream:
// device->getTimer() (vt+0x38) ->getRealTime() (vt+0x8), stored at Application +0x5c and passed
// unchanged to srand48. Returns that +0x5c value. Init runs once per process (InitWin32 0x2d5821),
// so this is called once, by the application owner, before any lrand48 consumer exists.
std::uint32_t retailApplicationSeedRandom48(RetailRandom48& stream, RetailScenePoolTimer& deviceTimer);
