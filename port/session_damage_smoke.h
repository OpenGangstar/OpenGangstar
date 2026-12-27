#pragma once

// OG-536: --car-damage-smoke-test. The player shoots a car on the street until it burns, explodes and is gone, and every frame's
// draws of that car are compared with the original's rules (STATE_MACHINE.md "A damaged car"). Nothing writes the car's state.
#include "application_input_smoke.h"
#include "session_frame_renderer.h"

void runSessionCarDamageSmoke(const SessionInputSmoke& game, SessionFrameRenderer& frames);
