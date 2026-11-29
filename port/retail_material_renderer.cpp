#include "retail_material_renderer.h"

#include <array>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace {

using Class = RetailMaterialRendererClass;

// Vtable symbols and the methods at their address points (vtable + 12: vbase offset,
// offset-to-top, typeinfo), from libsanangeles.so. isTransparent / getVertexAttributeMask are
// the values the original methods return (og168_oracle.py).
constexpr std::array<RetailMaterialRendererRecord, 18> records{{
    {Class::solid, "CCommonGLMaterialRenderer_SOLID", 0x4a5018, 0x2cbea9, 0x2b8d25, 0x2b8d29, 0x2cb199, false, 0x15},
    {Class::solid2Layer, "CCommonGLMaterialRenderer_SOLID_2_LAYER", 0x4a4e38, 0x2cddb1, 0x2cc51d, 0x2b8d29, 0x2cb1a1, false, 0x35},
    {Class::solid2LayerDecal, "CCommonGLMaterialRenderer_SOLID_2_LAYER_DECAL", 0x4a4d48, 0x2cdb3d, 0x2cc05d, 0x2b8d29, 0x2cb1a5, false, 0x35},
    {Class::lightmap, "CCommonGLMaterialRenderer_LIGHTMAP", 0x4a47a8, 0x2cd151, 0x2cc3d9, 0x2b8d29, 0x2cb1d1, false, 0x35},
    {Class::detailMap, "CCommonGLMaterialRenderer_DETAIL_MAP", 0x4a46b8, 0x2ccfa1, 0x2cc335, 0x2b8d29, 0x2cb1d5, false, 0x35},
    {Class::sphereMap, "CCommonGLMaterialRenderer_SPHERE_MAP", 0x4a45c8, 0x2cb23d, 0x2cb2a1, 0x2b8d29, 0x2cb1d9, false, 0x17},
    {Class::reflection2Layer, "CCommonGLMaterialRenderer_REFLECTION_2_LAYER", 0x4a44d8, 0x2ccdf5, 0x2cc269, 0x2b8d29, 0x2cb1dd, false, 0x37},
    {Class::transparentAddColor, "CCommonGLMaterialRenderer_TRANSPARENT_ADD_COLOR", 0x4a4c58, 0x2cbfc5, 0x2cb229, 0x2cb1a9, 0x2cb1ad, true, 0x15},
    {Class::transparentAlphaChannel, "CCommonGLMaterialRenderer_TRANSPARENT_ALPHA_CHANNEL", 0x4a4988, 0x2cd64d, 0x2cb201, 0x2cb1c1, 0x2cb1c5, true, 0x15},
    {Class::transparentAlphaChannelRef, "CCommonGLMaterialRenderer_TRANSPARENT_ALPHA_CHANNEL_REF", 0x4a4898, 0x2cd4a9, 0x2cb1f1, 0x2cb1c9, 0x2cb1cd, false, 0x15},
    {Class::transparentVertexAlpha, "CCommonGLMaterialRenderer_TRANSPARENT_VERTEX_ALPHA", 0x4a4b68, 0x2cd991, 0x2cd805, 0x2cb1b1, 0x2cb1b5, true, 0x15},
    {Class::transparentReflection2Layer, "CCommonGLMaterialRenderer_TRANSPARENT_REFLECTION_2_LAYER", 0x4a43e8, 0x2ccc31, 0x2cc195, 0x2cb1e1, 0x2cb1e5, true, 0x37},
    {Class::unsupported, "CCommonGLMaterialRenderer_UNSUPPORTED", 0x4a5c80, 0x2d072d, 0x2b8d25, 0x2b8d29, 0x2d0025, false, 0x0},
    {Class::oneTextureBlend, "CCommonGLMaterialRenderer_ONETEXTURE_BLEND", 0x4a4f28, 0x2cc6e1, 0x2cc605, 0x2b8d29, 0x2cb19d, false, 0x15},
    {Class::transparentTextureVertexAlpha, "CCommonGLMaterialRenderer_TRANSPARENT_TEXTURE_VERTEX_ALPHA", 0x4a4a78, 0x2cbf29, 0x2cb215, 0x2cb1b9, 0x2cb1bd, true, 0x15},
    {Class::alpha2D, "CCommonGLMaterialRenderer_2D_ALPHA", 0x4a42f8, 0x2cc945, 0x2cc145, 0x2cb1e9, 0x2cb1ed, true, 0x15},
    {Class::gameSwf, "MaterialRenderer_GameSWF", 0x4aed88, 0x3cbc95, 0x2b8d25, 0x2b8d29, 0x3c6435, false, 0x15},
    {Class::customVertexColorAlpha, "CCustomMaterialRenderer_VERTEX_COLOR_ALPHA", 0x4a6478, 0x2d6af1, 0x2d6bcd, 0x2d6ab9, 0x2d6abd, false, 0x15},
}};

// sBuiltInMaterialTypeNames 0x47a9c8.
constexpr std::array<const char *, retailBuiltInMaterialRendererCount> builtInNames{
    "solid", "solid_2layer", "solid_2layer_decal", "lightmap", "lightmap_add", "lightmap_m2",
    "lightmap_m4", "lightmap_light", "lightmap_light_m2", "lightmap_light_m4", "detail_map",
    "sphere_map", "reflection_2layer", "trans_add", "trans_alphach", "trans_alphach_ref",
    "trans_vertex_alpha", "trans_reflection_2layer", "normalmap_solid", "normalmap_trans_add",
    "normalmap_trans_vertexalpha", "parallaxmap_solid", "parallaxmap_trans_add",
    "parallaxmap_trans_vertexalpha", "onetexture_blend", "trans_texture_vertex_alpha", "2d_alpha"};

constexpr std::array<Class, retailBuiltInMaterialRendererCount> builtInClasses{
    Class::solid, Class::solid2Layer, Class::solid2LayerDecal,
    Class::lightmap, Class::lightmap, Class::lightmap, Class::lightmap, Class::lightmap, Class::lightmap, Class::lightmap,
    Class::detailMap, Class::sphereMap, Class::reflection2Layer, Class::transparentAddColor,
    Class::transparentAlphaChannel, Class::transparentAlphaChannelRef, Class::transparentVertexAlpha,
    Class::transparentReflection2Layer,
    Class::unsupported, Class::unsupported, Class::unsupported, Class::unsupported, Class::unsupported, Class::unsupported,
    Class::oneTextureBlend, Class::transparentTextureVertexAlpha, Class::alpha2D};

constexpr std::uint32_t glOne = 1, glOneMinusSrcColor = 0x301, glSrcAlpha = 0x302, glOneMinusSrcAlpha = 0x303;
constexpr std::uint32_t glGreater = 0x204, glBlend = 0xbe2, glAlphaTest = 0xbc0;
constexpr std::uint32_t glModulate = 0x2100, glDecal = 0x2101, glReplace = 0x1e01, glCombine = 0x8570;

using State = RetailMaterialRendererState;
// {units, basic, blend, fromMaterial, src, dst, alphaTest, func, ref, env, unsetDisable, unsetEnv}
constexpr State none{};
constexpr State stateOf(Class c, std::uint32_t type) {
    switch (c) {
    case Class::solid: // 0x2cbea9: disableTextures(1), setTexture(0), basic states, stage-0 MODULATE
        return {1, true, false, false, 0, 0, false, 0, 0, glModulate, 0, 0};
    case Class::solid2Layer:      // 0x2cddb1: two units; stage state through driver vt+0x30
    case Class::solid2LayerDecal: // 0x2cdb3d
    case Class::detailMap:        // 0x2ccfa1 (unset 0x2cc335: unit 1 MODULATE)
    case Class::reflection2Layer: // 0x2ccdf5
        return {2, true, false, false, 0, 0, false, 0, 0, 0, 0, c == Class::detailMap ? glModulate : 0};
    case Class::lightmap: // 0x2cd151: types 3..6 REPLACE, 7..9 MODULATE (stage-0 env)
        return {2, true, false, false, 0, 0, false, 0, 0, type >= 7 ? glModulate : glReplace, 0, 0};
    case Class::sphereMap: // 0x2cb23d
        return {1, true, false, false, 0, 0, false, 0, 0, 0, 0, 0};
    case Class::transparentAddColor: // 0x2cbfc5: glBlendFunc(SRC_ALPHA, ONE), BLEND; unset 0x2cb229
        return {1, true, true, false, glSrcAlpha, glOne, false, 0, 0, glModulate, glBlend, 0};
    case Class::transparentAlphaChannel: // 0x2cd64d: COMBINE (RGB modulate, alpha replace), SRC_ALPHA / 1-SRC_ALPHA
        return {1, true, true, false, glSrcAlpha, glOneMinusSrcAlpha, false, 0, 0, glCombine, glBlend, 0};
    case Class::transparentAlphaChannelRef: // 0x2cd4a9: ALPHA_TEST, glAlphaFunc(GREATER, 0.5f)
        return {1, true, false, false, 0, 0, true, glGreater, 0x3f000000, glCombine, glAlphaTest, 0};
    case Class::transparentVertexAlpha: // 0x2cd991: ONE / 1-SRC_ALPHA; unset 0x2cd805 restores MODULATE
        return {1, true, true, false, glOne, glOneMinusSrcAlpha, false, 0, 0, glCombine, glBlend, glModulate};
    case Class::transparentReflection2Layer: // 0x2ccc31: ONE / 1-SRC_COLOR
        return {2, true, true, false, glOne, glOneMinusSrcColor, false, 0, 0, 0, glBlend, 0};
    case Class::unsupported: // 0x2d072d: os::Printer::log only
        return none;
    case Class::oneTextureBlend: // 0x2cc6e1: factors unpacked from MaterialTypeParam (default 0: ZERO, ZERO)
        return {1, true, true, true, 0, 0, false, 0, 0, glCombine, glBlend, glModulate};
    case Class::transparentTextureVertexAlpha: // 0x2cbf29: SRC_ALPHA / 1-SRC_ALPHA
        return {1, true, true, false, glSrcAlpha, glOneMinusSrcAlpha, false, 0, 0, glModulate, glBlend, 0};
    case Class::alpha2D: // 0x2cc945: BLEND, SRC_ALPHA / 1-SRC_ALPHA, setTexture(0), no disableTextures
        return {0, true, true, false, glSrcAlpha, glOneMinusSrcAlpha, false, 0, 0, glModulate, glBlend, 0};
    case Class::gameSwf:
        // 0x3cbc95: disableTextures(2), stages 0 and 1; glBlendFunc by int(MaterialTypeParam)
        // (cases 3, 4, 13). The default case passes the r0/r1 values (this, lastMaterial). The
        // per-parameter state is retailGameSwfMaterialState.
        return {2, true, true, true, 0xffffffffu, 0xffffffffu, false, 0, 0, 0, 0, 0};
    case Class::customVertexColorAlpha: // 0x2d6af1: setTexture(0), basic states, DECAL; unset 0x2d6bcd MODULATE
        return {0, true, false, false, 0, 0, false, 0, 0, glDecal, 0, glModulate};
    }
    return none;
}

std::string hex(std::uint32_t v) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%#x", v);
    return v ? buffer : "0x0";
}

} // namespace

const RetailMaterialRendererRecord &retailMaterialRendererRecord(RetailMaterialRendererClass c) {
    const auto index = static_cast<std::size_t>(c);
    if (index >= records.size() || records[index].rendererClass != c)
        throw std::runtime_error("Unknown original material renderer class " + std::to_string(index));
    return records[index];
}

RetailMaterialRendererState RetailMaterialRenderer::state(std::uint32_t materialType) const {
    if (rendererClass == Class::lightmap && (materialType < 3 || materialType > 9))
        throw std::runtime_error("The lightmap renderer is registered only for material types 3..9");
    return stateOf(rendererClass, materialType);
}

std::int32_t RetailMaterialRendererRegistry::addMaterialRenderer(const std::shared_ptr<RetailMaterialRenderer> &renderer,
                                                                 const char *name) {
    if (!renderer) return -1;
    Entry entry;
    entry.renderer = renderer;
    if (name) entry.name = name;
    else if (entries.size() <= 26) entry.name = builtInNames[entries.size()];
    entries.push_back(std::move(entry));
    renderer->grab();
    return static_cast<std::int32_t>(entries.size()) - 1;
}

std::int32_t RetailMaterialRendererRegistry::addAndDropMaterialRenderer(const std::shared_ptr<RetailMaterialRenderer> &renderer) {
    const auto id = addMaterialRenderer(renderer, nullptr);
    if (renderer) renderer->drop();
    return id;
}

RetailMaterialRenderer *RetailMaterialRendererRegistry::getMaterialRenderer(std::uint32_t id) const {
    return id < entries.size() ? entries[id].renderer.get() : nullptr;
}

const char *RetailMaterialRendererRegistry::getMaterialRendererName(std::uint32_t id) const {
    return id < entries.size() ? entries[id].name.c_str() : nullptr;
}

void RetailMaterialRendererRegistry::setMaterialRendererName(std::int32_t id, const char *name) {
    if (id <= 26 || id >= static_cast<std::int32_t>(entries.size())) return;
    entries[static_cast<std::size_t>(id)].name = name ? name : "";
}

const char *retailBuiltInMaterialTypeName(std::uint32_t id) {
    if (id >= builtInNames.size()) throw std::runtime_error("No built-in material type " + std::to_string(id));
    return builtInNames[id];
}

RetailMaterialRendererClass retailBuiltInMaterialRendererClass(std::uint32_t id) {
    if (id >= builtInClasses.size()) throw std::runtime_error("No built-in material renderer " + std::to_string(id));
    return builtInClasses[id];
}

void retailCreateMaterialRenderers(RetailMaterialRendererRegistry &registry) {
    const auto make = [](Class c) { return std::make_shared<RetailMaterialRenderer>(c); };
    registry.addAndDropMaterialRenderer(make(Class::solid));
    registry.addAndDropMaterialRenderer(make(Class::solid2Layer));
    registry.addAndDropMaterialRenderer(make(Class::solid2LayerDecal));
    // 0x2d01ea..0x2d02a0: one LIGHTMAP object, seven vt+0x150 registrations, one drop.
    const auto lightmap = make(Class::lightmap);
    for (int i = 0; i < 7; ++i) registry.addMaterialRenderer(lightmap, nullptr);
    lightmap->drop();
    for (const auto c : {Class::detailMap, Class::sphereMap, Class::reflection2Layer, Class::transparentAddColor,
                         Class::transparentAlphaChannel, Class::transparentAlphaChannelRef,
                         Class::transparentVertexAlpha, Class::transparentReflection2Layer})
        registry.addAndDropMaterialRenderer(make(c));
    // 0x2d056e..0x2d060e: one UNSUPPORTED object (normal and parallax maps), six registrations.
    const auto unsupported = make(Class::unsupported);
    for (int i = 0; i < 6; ++i) registry.addMaterialRenderer(unsupported, nullptr);
    unsupported->drop();
    for (const auto c : {Class::oneTextureBlend, Class::transparentTextureVertexAlpha, Class::alpha2D})
        registry.addAndDropMaterialRenderer(make(c));
}

std::int32_t retailRenderHandlerMaterialRenderer(RetailMaterialRendererRegistry &registry,
                                                 std::shared_ptr<RetailMaterialRenderer> &renderer) {
    static constexpr const char *name = "MaterialRenderer_GameSWF";
    const auto count = registry.getMaterialRendererCount();
    renderer.reset();
    std::int32_t type = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (std::string_view(registry.getMaterialRendererName(i)) != name) continue;
        renderer = registry.all()[i].renderer;
        renderer->grab();
        type = static_cast<std::int32_t>(i);
    }
    if (!renderer) {
        renderer = std::make_shared<RetailMaterialRenderer>(Class::gameSwf);
        type = registry.addMaterialRenderer(renderer, name);
    }
    return type;
}

std::shared_ptr<RetailMaterialRenderer> retailCreateApplicationMaterialRenderer() {
    return std::make_shared<RetailMaterialRenderer>(Class::customVertexColorAlpha);
}

void retailGS3DStuffAddMaterialRenderer(RetailMaterialRendererRegistry &registry,
                                        const std::shared_ptr<RetailMaterialRenderer> &applicationRenderer) {
    registry.addMaterialRenderer(applicationRenderer, nullptr);
}

RetailVulkanMaterialPath retailVulkanMaterialPath(RetailMaterialRendererClass c, std::uint32_t materialType) {
    switch (c) {
    case Class::solid:
    case Class::reflection2Layer:
    case Class::transparentAddColor:
    case Class::transparentAlphaChannel:
    case Class::transparentAlphaChannelRef:
    case Class::transparentReflection2Layer:
    case Class::transparentTextureVertexAlpha:
        return RetailVulkanMaterialPath::cityMaterial;
    case Class::lightmap:
        // OG-027 implements the lightmap equation of type 3 only; 4..9 (add, m2, m4, light*)
        // change the stage-1 combiner and have no Vulkan path.
        return materialType == 3 ? RetailVulkanMaterialPath::cityMaterial : RetailVulkanMaterialPath::none;
    case Class::customVertexColorAlpha:
        return RetailVulkanMaterialPath::skyDecal;
    case Class::gameSwf:
        return RetailVulkanMaterialPath::gameSwf;
    case Class::solid2Layer:
    case Class::solid2LayerDecal:
    case Class::detailMap:
    case Class::sphereMap:
    case Class::transparentVertexAlpha:
    case Class::unsupported:
    case Class::oneTextureBlend:
    case Class::alpha2D:
        return RetailVulkanMaterialPath::none;
    }
    return RetailVulkanMaterialPath::none;
}

RetailVulkanMaterialPath retailSelectVulkanMaterial(const RetailMaterialRendererRegistry &registry,
                                                    std::uint32_t materialType) {
    const auto *renderer = registry.getMaterialRenderer(materialType);
    if (!renderer)
        throw std::runtime_error("Material type " + std::to_string(materialType) + " has no registered renderer");
    const auto path = retailVulkanMaterialPath(renderer->rendererClass, materialType);
    if (path == RetailVulkanMaterialPath::none)
        throw std::runtime_error(std::string("Original material renderer ") + renderer->record().className +
                                 " (material type " + std::to_string(materialType) +
                                 ") has no Vulkan path (MATERIAL_RENDERERS.md)");
    return path;
}

RetailVulkanMaterialPath retailBuiltInVulkanMaterialPath(std::uint32_t materialType) {
    if (materialType >= retailBuiltInMaterialRendererCount) return RetailVulkanMaterialPath::none;
    return retailVulkanMaterialPath(retailBuiltInMaterialRendererClass(materialType), materialType);
}

RetailGameSwfMaterialState retailGameSwfMaterialState(std::int32_t materialTypeParam) {
    switch (materialTypeParam) {
    case 3:
        return {true, 0x306, glOneMinusSrcAlpha, true};
    case 4:
        return {true, glOne, glOneMinusSrcColor, true};
    case 13:
        return {true, 0x306, glOne, true};
    default:
        return {false, 0, 0, false};
    }
}

std::int32_t retailGameSwfMaterialTypeParam(float materialTypeParam) {
    if (!(materialTypeParam > -2147483648.f && materialTypeParam < 2147483648.f))
        throw std::runtime_error("MaterialTypeParam " + std::to_string(materialTypeParam) +
                                 " is outside __aeabi_f2iz's defined range");
    return static_cast<std::int32_t>(materialTypeParam);
}

void retailGameSwfSetBlendMode(RetailGameSwfMaterial &material, std::uint32_t mode, std::uint32_t gameSwfType) {
    if (material.type == 0) return;
    if (mode <= 13 && ((1u << mode) & 0x2018u)) {
        material.type = gameSwfType;
        material.typeParam = static_cast<float>(mode); // __aeabi_ui2f
        return;
    }
    material.type = retailGameSwfNormalMaterialType;
}

std::string retailMaterialRendererDump(const RetailMaterialRendererRegistry &registry) {
    std::string out;
    const auto &entries = registry.all();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto &renderer = *entries[i].renderer;
        const auto &record = renderer.record();
        const auto s = renderer.state(static_cast<std::uint32_t>(i));
        std::string blend = "none";
        if (s.blend)
            blend = s.blendSrc == 0xffffffffu ? "dynamic" : hex(s.blendSrc) + "," + hex(s.blendDst);
        const std::string alpha = s.alphaTest ? hex(s.alphaFunc) + "," + hex(s.alphaRefBits) : "none";
        out += std::to_string(i) + " " + record.className + " name=" + (entries[i].name.empty() ? "-" : entries[i].name) +
               " refs=" + std::to_string(renderer.referenceCount) + " transparent=" + (record.transparent ? "1" : "0") +
               " mask=" + hex(record.vertexAttributeMask) + " units=" + std::to_string(s.textureUnits) +
               " basic=" + (s.basicRenderStates ? "1" : "0") + " blend=" + blend + " alpha=" + alpha +
               " env=" + (s.textureEnvMode ? hex(s.textureEnvMode) : "0") +
               " unset=" + (s.unsetDisable ? hex(s.unsetDisable) : "-") +
               " unsetEnv=" + (s.unsetTextureEnvMode ? hex(s.unsetTextureEnvMode) : "0") + "\n";
    }
    return out;
}
