// OG-237 fixed-function fog (port/FOG.md): the GS3DStuff::load step-12 setFog (retailSessionFog,
// OG-167) on RetailVideoDriverFog (OG-191, CCommonGLDriver::setFog 0x2c54d1), the GL ES 1.1 linear
// fog equation (section 3.8), loadCityPart's material flags and the GL_FOG flag
// setBasicRenderStates 0x2c6661 reads. Expected values
// are written from the GL ES 1.1 specification and the original's instructions, not from the
// functions under test. `--assets <dir>` adds the retail PhonePerformanceProfiles.gmap record 0.
#include "retail_batch_grid.h"
#include "retail_fog.h"
#include "retail_session.h"
#include "retail_sky.h"

#include "filesystem.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool value, const std::string &message) {
    if (!value) throw std::runtime_error(message);
}
std::uint32_t bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, sizeof word);
    return word;
}
template <class F> bool rejected(F &&f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

// GS3DStuff::load step 12 with the Android profile (record 0: +0 = 8000, +4 = 18000): SColor
// bytes a0 da ff ff, linear, 18000 - 13000, 18000 + 10000, 1e-5, pixelFog false, rangeFog false,
// through RetailVideoDriverFog::setFog (OG-191, the CCommonGLDriver::setFog 0x2c54d1 owner).
void step12(const RetailVideoDriverFog &gl, const char *what) {
    require(gl.set && gl.linear && gl.color == 0xffffdaa0u && !gl.pixelFog && !gl.rangeFog,
            std::string(what) + ": CNullDriver fields");
    require(gl.glMode == 0x2601, std::string(what) + ": GL_FOG_MODE GL_LINEAR (glFogf 0x0b65, 9729.0f)");
    require(gl.glStart == 5000.f && gl.glEnd == 28000.f, std::string(what) + ": GL_FOG_START 5000, GL_FOG_END 28000");
    require(gl.glDensity == 1.f, std::string(what) + ": GL_FOG_DENSITY keeps its GL ES initial 1 (not sent for linear fog)");
    require(gl.glHint == 0x1101, std::string(what) + ": glHint(GL_FOG_HINT, GL_FASTEST) for pixelFog false");
    // __aeabi_i2f(byte) * 0x3b808081 for bytes 0..3 = a0 da ff ff: red 160, green 218, blue 255.
    require(bits(gl.glColor[0]) == 0x3f20a0a1u && bits(gl.glColor[1]) == 0x3f5adadcu &&
                bits(gl.glColor[2]) == 0x3f800000u && bits(gl.glColor[3]) == 0x3f800000u,
            std::string(what) + ": GL_FOG_COLOR (160, 218, 255, 255) * 0x3b808081");
}

void synthetic() {
    // The world-load composition: step 0's profile, then step 12's setFog on a fresh driver.
    RetailPerformanceProfileState profile;
    require(rejected([&] { retailWorldLoadGlFog(profile); }), "step-12 fog before step 0");
    profile.loaded = true;
    profile.profile.unknown4 = 18000;
    const auto gl = retailWorldLoadGlFog(profile);
    step12(gl, "retailWorldLoadGlFog");

    // A GL_EXP state has no linear equation.
    RetailVideoDriverFog exp;
    exp.setFog(0x11223344u, false, 1, 2, 0.25f, true, false);
    require(rejected([&] { retailGlLinearFogFactor(exp, 1); }), "the linear equation rejects a GL_EXP state");

    // GL ES 1.1 section 3.8, GL_LINEAR: f = (e - c) / (e - s), clamped to [0, 1].
    struct Row { float c; double f; } rows[]{
        {0, 1}, {4999, 1}, {5000, 1}, {9000, 19000.0 / 23000}, {16500, 0.5}, {27999, 1.0 / 23000}, {28000, 0}, {40000, 0}};
    for (const auto &row : rows) {
        const auto f = retailGlLinearFogFactor(gl, row.c);
        require(std::fabs(f - row.f) <= 1e-6, "linear fog factor at c = " + std::to_string(row.c));
    }
    // C' = f C + (1 - f) Cf for RGB, alpha unchanged.
    const std::array<float, 4> c{0.2f, 0.4f, 0.6f, 0.3f};
    const auto half = retailGlFogBlend(gl, c, 0.5f);
    require(std::fabs(half[0] - (0.1 + 0.5 * 160.0 / 255)) < 1e-6 && std::fabs(half[1] - (0.2 + 0.5 * 218.0 / 255)) < 1e-6 &&
                std::fabs(half[2] - 0.8) < 1e-6 && half[3] == 0.3f,
            "fog blend f = 0.5");
    require(retailGlFogBlend(gl, c, 1) == c, "fog blend f = 1 keeps the color");
    const auto full = retailGlFogBlend(gl, c, 0);
    require(full[0] == gl.glColor[0] && full[1] == gl.glColor[1] && full[2] == gl.glColor[2] && full[3] == 0.3f,
            "fog blend f = 0 is the fog color with the fragment alpha");

    // GL_FOG per material: flags40 bit 0x10. The SMaterial default (flags40 0x387) is off;
    // public flag 16 sets it (GS3DStuff::SetMaterialFlag(node, 16, true) in loadCityPart,
    // LevelObject and the character / weapon / explosion paths).
    RetailMaterialState material;
    require(!retailMaterialFogEnabled(material), "SMaterial default: GL_FOG off");
    material.setFlag(16, true);
    require(retailMaterialFogEnabled(material) && material.flags == 0x397u, "SetMaterialFlag 16 enables GL_FOG");
    material.setFlag(16, false);
    require(!retailMaterialFogEnabled(material), "SetMaterialFlag 16 false disables GL_FOG");
    // loadCityPart 0x2df262..0x2df27c: setFlag 2, 4, 16 (true) on a decoded city material. On the
    // SMaterial default only 16 changes state: flags40 |= 0x10 and, as a mask below 0x20, dirty |= 1.
    RetailMaterialState part;
    part.dirtyFlags = 0xfe;
    retailLoadCityPartMaterialFlags(part);
    require(part.flags == 0x397u && part.vertexColorControl == 1u && part.dirtyFlags == 0xffu &&
                retailMaterialFogEnabled(part),
            "loadCityPart SetMaterialFlag 2/4/16");
    // CustomSkyBoxSceneNode ctor 0x2f96e9 turns flag 16 off (SKY.md); the step-8 sun glow keeps
    // the billboard default (flags 2/128/256/512 off, 16 untouched: off).
    RetailSkyTextureState texture;
    const RetailSkyBox sky(1, texture, 2, RetailBillboardPoint{});
    require(!retailMaterialFogEnabled(sky.material().state), "the sky box draws without GL_FOG");
    const auto glow = retailCreateSunGlow(3, RetailBillboardPoint{});
    require(!retailMaterialFogEnabled(glow.billboard.material().state), "the sun glow draws without GL_FOG");
    std::cout << "Synthetic fog checks passed\n";
}

void retail(const std::filesystem::path &directory) {
    ResourceFileSystem disk(directory);
    RetailPerformanceProfileState profile;
    retailLoadPerformanceProfile(disk, "./PhonePerformanceProfiles.gmap", profile);
    require(profile.profile.unknown0 == 8000 && profile.profile.unknown4 == 18000, "PhonePerformanceProfiles.gmap record 0: +0 8000, +4 18000");
    step12(retailWorldLoadGlFog(profile), "retail step-12 fog");
    std::cout << "Retail fog checks passed\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        synthetic();
        if (argc == 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
        else if (argc != 1)
            throw std::invalid_argument("usage: retail_fog_test [--assets <dir>]");
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
