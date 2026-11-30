#pragma once

// OG-237: the original's fixed-function fog as the Vulkan city pipeline draws it (port/FOG.md).
//
//   GS3DStuff::load step 12 0x2e03e4..0x2e042a   driver->setFog (vt+0xe8): retailSessionFog (OG-167)
//   CCommonGLDriver::setFog 0x2c54d1             RetailVideoDriverFog::setFog (OG-191,
//                                                world_host_boundary.h), the single owner of the
//                                                CNullDriver fields and the GL fog state
//   CCommonGLDriver::setBasicRenderStates 0x2c6661  glEnable / glDisable(GL_FOG) from the
//                                                material's flags40 bit 0x10 (retailMaterialFogEnabled)
//
// The city pipeline evaluates the GL ES 1.1 linear fog (section 3.8) per vertex, as the original's
// GL_FOG_HINT GL_FASTEST allows; retailGlLinearFogFactor / retailGlFogBlend are the CPU statement
// of the same equations over RetailVideoDriverFog's GL state.

#include "retail_material.h"
#include "retail_performance_profile.h"
#include "world_host_boundary.h"

#include <array>
#include <cstdint>

// SMaterial flags40 bit setBasicRenderStates tests before glEnable/glDisable(GL_FOG 0x0b60)
// (0x2c6808..0x2c681a with a full reset, 0x2c6900..0x2c6912 against the last material). The
// public flag is the same value: SMaterial::setFlag(16, ...) (MaterialFlag16) stores it there.
inline constexpr std::uint32_t retailMaterialFogFlag = 0x10;

// The driver fog after GS3DStuff::load step 12 over a loaded performance profile: a fresh
// RetailVideoDriverFog (GL ES 1.1 initial GL state) given RetailVideoDriverFog::setFog with
// retailSessionFog(profile +4), as RetailWorldSessionBoundary::applyFog passes it. Throws when
// step 0 has not loaded the profile (the session's setFog check).
RetailVideoDriverFog retailWorldLoadGlFog(const RetailPerformanceProfileState &);

// GL ES 1.1 section 3.8, GL_LINEAR: f = (glEnd - c) / (glEnd - glStart), clamped to [0, 1]. c is the
// eye-coordinate distance; ES allows |z_e| (the original enables no range fog). Throws for a GL
// state that is not linear (the Vulkan pipeline has only the linear equation).
float retailGlLinearFogFactor(const RetailVideoDriverFog &, float eyeDistance);

// GL ES 1.1 section 3.8: C' = f * C + (1 - f) * glColor for R, G and B; fog leaves A unchanged.
// The incoming color is the clamped texture-environment result.
std::array<float, 4> retailGlFogBlend(const RetailVideoDriverFog &, const std::array<float, 4> &rgba, float factor);

// GL_FOG for a draw: setBasicRenderStates enables it exactly when flags40 & 0x10.
inline bool retailMaterialFogEnabled(const RetailMaterialState &material) {
    return (material.flags & retailMaterialFogFlag) != 0;
}
