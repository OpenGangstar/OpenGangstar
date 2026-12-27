#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include <stdexcept>
#include <string>

// OG-762: the output device failed or is gone. The game goes on without it (wave_output.h).
struct WaveDeviceError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Every failure is one of the device: a driver may answer a lost one with any result. What the port hands over is checked
// before the call instead (wave_output.cpp).
inline void checkWaveOutput(MMRESULT result, const char* action)
{
    if (result == MMSYSERR_NOERROR) return;
    throw WaveDeviceError(std::string(action) + " failed with MMRESULT " + std::to_string(result));
}
