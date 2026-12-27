// OG-168: the material-renderer registry against the original code (MATERIAL_RENDERERS.md).
// The fixture is og168_oracle.py's execution of the original createMaterialRenderers 0x2d00e1,
// addMaterialRenderer 0x2c28cd, the render_handler_irrlicht name search 0x3cb8d4, two
// GS3DStuff::load stage-0 registrations and every renderer's onSetMaterial / onUnsetMaterial.
#include "bres_material.h"
#include "retail_material_renderer.h"
#include "retail_sky.h"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

const char *const original =
#include "retail_material_renderer_original.inc"
    ;

void require(bool condition, const std::string &message) {
    if (!condition) throw std::runtime_error(message);
}

template <class F> void requireThrows(F &&f, const std::string &message) {
    try {
        f();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error(message);
}

using Class = RetailMaterialRendererClass;
using Path = RetailVulkanMaterialPath;

// The application start-up order (Application::Init: the driver, then RenderFX::Initialize's
// render handler) and the first world load (GS3DStuff::load stage 0).
struct Startup {
    RetailMaterialRendererRegistry driver;
    std::shared_ptr<RetailMaterialRenderer> handler, secondHandler;
    std::shared_ptr<RetailMaterialRenderer> application = retailCreateApplicationMaterialRenderer();
    std::int32_t handlerType = -2, secondHandlerType = -2;
    Startup() {
        retailCreateMaterialRenderers(driver);
        handlerType = retailRenderHandlerMaterialRenderer(driver, handler);
        // A second render handler finds the named renderer instead of registering another.
        secondHandlerType = retailRenderHandlerMaterialRenderer(driver, secondHandler);
    }
};

void registry() {
    Startup s;
    require(s.handlerType == 27 && s.secondHandlerType == 27 && s.handler == s.secondHandler,
            "The GameSWF renderer is id 27 and is registered once (0x3cb8d4..0x3cb9b0)");
    require(s.driver.getMaterialRendererCount() == 28, "createMaterialRenderers registers 27 renderers");
    retailGS3DStuffAddMaterialRenderer(s.driver, s.application);
    require(s.driver.getMaterialRenderer(retailSkyBoxMaterialType) == s.application.get(),
            "The sky box's type 28 is the custom renderer after start-up and the first load");
    // A second world load (GS3DStuff::load stage 0 again) registers the same object again.
    retailGS3DStuffAddMaterialRenderer(s.driver, s.application);
    require(s.driver.getMaterialRenderer(29) == s.application.get(), "A reload appends the custom renderer as 29");
    require(s.driver.addMaterialRenderer(nullptr, nullptr) == -1, "A null renderer returns -1 (0x2c2980)");
    require(s.driver.getMaterialRendererCount() == 30, "A null renderer is not registered");
    const auto dump = retailMaterialRendererDump(s.driver);
    if (dump != original) {
        std::cerr << "native:\n" << dump << "original:\n" << original;
        throw std::runtime_error("The registry differs from the original execution");
    }
    require(!s.driver.getMaterialRenderer(30) && !s.driver.getMaterialRendererName(30) &&
                !s.driver.getMaterialRenderer(0xffffffffu),
            "Out-of-range ids return null (unsigned compare at 0x2c0780 / 0x2c1034)");
    require(std::strcmp(s.driver.getMaterialRendererName(28), "") == 0, "The custom renderer is unnamed");
    require(s.driver.getMaterialRenderer(3) == s.driver.getMaterialRenderer(9) &&
                s.driver.getMaterialRenderer(18) == s.driver.getMaterialRenderer(23),
            "Lightmap and unsupported ids share one renderer object each");
    // setMaterialRendererName 0x2c1eed: built-in names are fixed.
    s.driver.setMaterialRendererName(26, "x");
    s.driver.setMaterialRendererName(30, "x");
    require(std::string_view(s.driver.getMaterialRendererName(26)) == "2d_alpha", "Built-in names cannot be renamed");
    s.driver.setMaterialRendererName(28, "custom");
    require(std::string_view(s.driver.getMaterialRendererName(28)) == "custom", "A later id can be renamed");
    // Names after id 26 are not built-in: an unnamed registration at 27 stays empty.
    RetailMaterialRendererRegistry fresh;
    retailCreateMaterialRenderers(fresh);
    fresh.addMaterialRenderer(retailCreateApplicationMaterialRenderer(), nullptr);
    require(std::strcmp(fresh.getMaterialRendererName(27), "") == 0, "Only ids 0..26 take built-in names (0x2c296e)");
    for (std::uint32_t i = 0; i < retailBuiltInMaterialRendererCount; ++i)
        require(std::string_view(fresh.getMaterialRendererName(i)) == retailBuiltInMaterialTypeName(i) &&
                    fresh.getMaterialRenderer(i)->rendererClass == retailBuiltInMaterialRendererClass(i),
                "Built-in id " + std::to_string(i));
}

void vulkanPaths() {
    Startup s;
    retailGS3DStuffAddMaterialRenderer(s.driver, s.application);
    // The ids the game's code assigns (SetMaterialType / SetMaterialTypeCondition / ctors).
    const std::pair<std::uint32_t, Path> used[] = {
        {0, Path::cityMaterial},   // Collada default, NPC / vehicle restore
        {3, Path::cityMaterial},   // prepareMaterial lightmap
        {12, Path::cityMaterial},  // prepareMaterial reflection
        {13, Path::cityMaterial},  // trans_add: repair light, sun glow
        {14, Path::cityMaterial},  // trans_alphach: prepareMaterial, billboards
        {15, Path::cityMaterial},  // SetMaterialTypeCondition props_alpha
        {17, Path::cityMaterial},  // prepareMaterial transparent reflection
        {25, Path::cityMaterial},  // NPC fade, vehicle glass / shadow, particles
        {27, Path::gameSwf},       // render_handler_irrlicht +0x238
        {28, Path::skyDecal},      // CustomSkyBoxSceneNode
    };
    for (const auto &[type, path] : used)
        require(retailSelectVulkanMaterial(s.driver, type) == path, "Vulkan path of material type " + std::to_string(type));
    for (const std::uint32_t type : {1u, 2u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 16u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 26u})
        requireThrows([&] { retailSelectVulkanMaterial(s.driver, type); },
                      "Material type " + std::to_string(type) + " must throw: it has no Vulkan path");
    requireThrows([&] { retailSelectVulkanMaterial(s.driver, 29); }, "An unregistered id must throw");
    // The existing Vulkan selection (CityMaterialMode) is the registry's built-in path, and its
    // transparency is the original isTransparent.
    for (std::uint32_t type = 0; type < 64; ++type) {
        const auto mode = static_cast<CityMaterialMode>(type);
        const bool city = retailBuiltInVulkanMaterialPath(type) == Path::cityMaterial;
        require(cityMaterialModeSupported(mode) == city, "cityMaterialModeSupported(" + std::to_string(type) + ")");
        if (city)
            require(cityMaterialTransparent(mode) ==
                        retailMaterialRendererRecord(retailBuiltInMaterialRendererClass(type)).transparent,
                    "cityMaterialTransparent(" + std::to_string(type) + ")");
    }
    // The pipelines' GL state (vulkan.cpp reads these).
    const auto state = [](Class c, std::uint32_t type) { return RetailMaterialRenderer(c).state(type); };
    require(state(Class::transparentAddColor, 13).blendSrc == 0x302 && state(Class::transparentAddColor, 13).blendDst == 1,
            "trans_add glBlendFunc(SRC_ALPHA, ONE) 0x2cbfc5");
    require(state(Class::transparentReflection2Layer, 17).blendSrc == 1 &&
                state(Class::transparentReflection2Layer, 17).blendDst == 0x301,
            "trans_reflection_2layer glBlendFunc(ONE, ONE_MINUS_SRC_COLOR) 0x2ccc31");
    require(!state(Class::customVertexColorAlpha, 28).blend && state(Class::customVertexColorAlpha, 28).textureEnvMode == 0x2101,
            "custom renderer: GL_DECAL, no blending (0x2d6af1)");
    require(state(Class::transparentAlphaChannelRef, 15).alphaTest && !state(Class::transparentAlphaChannelRef, 15).blend,
            "trans_alphach_ref: alpha test GREATER 0.5, no blending (0x2cd4a9)");
    requireThrows([&] { RetailMaterialRenderer(Class::lightmap).state(2); }, "The lightmap object has no type 2 state");
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc > 1 && std::string_view(argv[1]) == "--dump") {
            Startup s;
            retailGS3DStuffAddMaterialRenderer(s.driver, s.application);
            retailGS3DStuffAddMaterialRenderer(s.driver, s.application);
            std::cout << retailMaterialRendererDump(s.driver);
            return 0;
        }
        registry();
        vulkanPaths();
        std::cout << "retail material renderer tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
