#pragma once

// OG-358: irr::os::Timer's virtual timer (irros.cpp; class statics LastVirtualTime 0x4b6148, StartRealTime
// 0x4b614c, StaticTime 0x4b6150, TickCount 0x4b6154, VirtualTimerStopCounter 0x4b6144 (.bss 0) and
// VirtualTimerSpeed 0x4b4de0 (.data 1.0f)). CCustomSceneManager::update 0x2d7179 reads it through getTime
// 0x1e088c (SCENE_MANAGER.md "update"). Its real-time source is the device's ITimer::getRealTime
// (os::Timer::getRealTime 0x1e0910, gettimeofday milliseconds as a u32); the native source is the session's
// RetailDeviceTimer (world_session.h), so the values differ from the original's only by that clock's epoch.

#include "retail_scene_pool.h"

#include <cstdint>

// __fixunssfsi 0x401034 (the library's own): NaN, negative and below-one values give 0; 2^32 and above saturate
// to 0xffffffff; otherwise the value truncated toward zero.
inline std::uint32_t retailFixunssfsi(float value) {
    if (value >= 4294967296.0f)
        return 0xffffffffu;
    if (value >= 1.0f)
        return static_cast<std::uint32_t>(value);
    return 0;
}

class RetailVirtualTimer {
  public:
    // CIrrDeviceStub::CIrrDeviceStub (C2 0x1dec9d at 0x1deda8, C1 0x1dee7d at 0x1defac) calls
    // os::Timer::initTimer 0x1e095c -> initVirtualTimer.
    explicit RetailVirtualTimer(RetailScenePoolTimer &realTimer) : real(realTimer) { initVirtualTimer(); }
    RetailVirtualTimer(const RetailVirtualTimer &) = delete;
    RetailVirtualTimer &operator=(const RetailVirtualTimer &) = delete;

    // initVirtualTimer 0x1e0938: StaticTime = StartRealTime = getRealTime().
    void initVirtualTimer() { staticTime = startRealTime = real.getRealTime(); }
    // tick 0x1e0a00 (appRun 0x2d26cc, before Application::Update): StaticTime = getRealTime(), ++TickCount.
    void tick() {
        staticTime = real.getRealTime();
        ++ticks;
    }
    // isStopped 0x1e0870: VirtualTimerStopCounter != 0.
    bool isStopped() const { return stopCounter != 0; }
    // getTime 0x1e088c: stopped, LastVirtualTime; else LastVirtualTime +
    // __fixunssfsi(ui2f(StaticTime - StartRealTime) * VirtualTimerSpeed) (u32 arithmetic).
    std::uint32_t getTime() const {
        if (isStopped())
            return lastVirtualTime;
        const float elapsed = static_cast<float>(staticTime - startRealTime); // __aeabi_ui2f
        return retailFixunssfsi(elapsed * speed) + lastVirtualTime;           // __aeabi_fmul, __fixunssfsi, adds
    }
    // setTime 0x1e0968: StaticTime = getRealTime(), LastVirtualTime = time, StartRealTime = StaticTime.
    void setTime(std::uint32_t time) {
        const std::uint32_t now = real.getRealTime();
        staticTime = now;
        lastVirtualTime = time;
        startRealTime = now;
    }
    // setSpeed 0x1e099c: setTime(getTime()), VirtualTimerSpeed = speed, then 0 when speed < 0 (fcmplt).
    void setSpeed(float value) {
        setTime(getTime());
        speed = value;
        if (value < 0.0f)
            speed = 0.0f;
    }
    // stopTimer 0x1e08e0: when running LastVirtualTime = getTime(); then --VirtualTimerStopCounter.
    void stopTimer() {
        if (!isStopped())
            lastVirtualTime = getTime();
        --stopCounter;
    }
    // startTimer 0x1e09d0: ++VirtualTimerStopCounter; when that leaves it running, setTime(LastVirtualTime).
    void startTimer() {
        ++stopCounter;
        if (!isStopped())
            setTime(lastVirtualTime);
    }

    // ---- the statics
    std::uint32_t lastVirtualTimeWord() const { return lastVirtualTime; }
    std::uint32_t startRealTimeWord() const { return startRealTime; }
    std::uint32_t staticTimeWord() const { return staticTime; }
    std::uint32_t tickCount() const { return ticks; }
    std::int32_t stopCounterWord() const { return stopCounter; }
    float speedWord() const { return speed; }

  private:
    RetailScenePoolTimer &real;
    std::uint32_t lastVirtualTime = 0, startRealTime = 0, staticTime = 0, ticks = 0;
    std::int32_t stopCounter = 0;
    float speed = 1.0f;
};
