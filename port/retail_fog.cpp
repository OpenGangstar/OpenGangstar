#include "retail_fog.h"

#include "retail_session.h"

#include <algorithm>
#include <stdexcept>

RetailVideoDriverFog retailWorldLoadGlFog(const RetailPerformanceProfileState &profile) {
    if (!profile.loaded)
        throw std::logic_error("GS3DStuff::load step 12 setFog before step 0 loadPerformanceProfile.");
    const auto fog = retailSessionFog(profile.profile.unknown4);
    RetailVideoDriverFog driver;
    driver.setFog(fog.color, fog.fogType != 0, fog.start, fog.end, fog.density, fog.pixelFog, fog.rangeFog);
    return driver;
}

float retailGlLinearFogFactor(const RetailVideoDriverFog &gl, float eyeDistance) {
    if (gl.glMode != RetailVideoDriverFog::glLinear) throw std::logic_error("The GL fog state is not GL_LINEAR.");
    return std::clamp((gl.glEnd - eyeDistance) / (gl.glEnd - gl.glStart), 0.f, 1.f);
}

std::array<float, 4> retailGlFogBlend(const RetailVideoDriverFog &gl, const std::array<float, 4> &rgba, float factor) {
    std::array<float, 4> out = rgba;
    for (int channel = 0; channel < 3; ++channel)
        out[channel] = factor * rgba[channel] + (1 - factor) * gl.glColor[channel];
    return out;
}
