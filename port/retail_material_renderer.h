#pragma once

// OG-168: the video driver's material-renderer registry (MATERIAL_RENDERERS.md).
//
//   CNullDriver::MaterialRenderers (driver +0x48: core::array<SMaterialRenderer>, 36-byte
//   elements: core::stringc Name, IMaterialRenderer* Renderer at +0x20; used count at +0x50)
//     addMaterialRenderer 0x2c28cd (driver vt+0x150), addAndDropMaterialRenderer 0x2bf921,
//     getMaterialRenderer 0x2c077d (vt+0x154), getMaterialRendererCount 0x2c0779 (vt+0x158),
//     getMaterialRendererName 0x2c1031 (vt+0x15c), setMaterialRendererName 0x2c1eed,
//     sBuiltInMaterialTypeNames 0x47a9c8 (27 names).
//   COpenGLESDriver::createMaterialRenderers 0x2d00e1: ids 0..26 (driver construction).
//   render_handler_irrlicht::render_handler_irrlicht 0x3cb7c5 (RenderFX::Initialize from
//     Application::Init): name search, then "MaterialRenderer_GameSWF" (id 27 after start-up).
//   Application::Init 0x2d5591: new CCustomMaterialRenderer_VERTEX_COLOR_ALPHA (0x2d5742..
//     0x2d5798) into Application::s_materialRenderer; GS3DStuff::load stage 0 (0x2dfbf4..0x2dfbfe)
//     registers it unnamed and discards the id (28 on the first load).
//
// A material type is an index into this array: SMaterial::MaterialType selects the renderer
// whose onSetMaterial sets the GL state. Each renderer class carries the state its original
// methods set (oracle: port/build/reviews/OG-168/og168_oracle.py over the original code) and
// the Vulkan path that reproduces it. Classes without a Vulkan path throw when selected.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The original IMaterialRenderer classes the game registers.
enum class RetailMaterialRendererClass : std::uint8_t {
    solid,                         // CCommonGLMaterialRenderer_SOLID
    solid2Layer,                   // CCommonGLMaterialRenderer_SOLID_2_LAYER
    solid2LayerDecal,              // CCommonGLMaterialRenderer_SOLID_2_LAYER_DECAL
    lightmap,                      // CCommonGLMaterialRenderer_LIGHTMAP (one object, ids 3..9)
    detailMap,                     // CCommonGLMaterialRenderer_DETAIL_MAP
    sphereMap,                     // CCommonGLMaterialRenderer_SPHERE_MAP
    reflection2Layer,              // CCommonGLMaterialRenderer_REFLECTION_2_LAYER
    transparentAddColor,           // CCommonGLMaterialRenderer_TRANSPARENT_ADD_COLOR
    transparentAlphaChannel,       // CCommonGLMaterialRenderer_TRANSPARENT_ALPHA_CHANNEL
    transparentAlphaChannelRef,    // CCommonGLMaterialRenderer_TRANSPARENT_ALPHA_CHANNEL_REF
    transparentVertexAlpha,        // CCommonGLMaterialRenderer_TRANSPARENT_VERTEX_ALPHA
    transparentReflection2Layer,   // CCommonGLMaterialRenderer_TRANSPARENT_REFLECTION_2_LAYER
    unsupported,                   // CCommonGLMaterialRenderer_UNSUPPORTED (one object, ids 18..23)
    oneTextureBlend,               // CCommonGLMaterialRenderer_ONETEXTURE_BLEND
    transparentTextureVertexAlpha, // CCommonGLMaterialRenderer_TRANSPARENT_TEXTURE_VERTEX_ALPHA
    alpha2D,                       // CCommonGLMaterialRenderer_2D_ALPHA
    gameSwf,                       // MaterialRenderer_GameSWF
    customVertexColorAlpha,        // CCustomMaterialRenderer_VERTEX_COLOR_ALPHA
};

// How the native Vulkan renderer reproduces a class.
enum class RetailVulkanMaterialPath : std::uint8_t {
    cityMaterial, // world_material_pipelines.cpp city.materialPipelines[type] + city.frag materialMode == type
    skyDecal,     // world_material_pipelines.cpp city.skyPipeline + city.frag materialMode 28 (GL_DECAL)
    gameSwf,      // menu_swf.cpp / menu_raster.cpp (the GameSWF render handler's own raster)
    none,         // no Vulkan path: selecting it throws
};

// The GL state the class's methods set, from the original code under a zeroed CCommonGLDriver
// (no texture-env cache, no extension flags), MaterialType = the registry id, default SMaterial
// (0x20e7ed) as both material and last material, resetAllRenderstates = true.
// GL enums: GL_ZERO 0, GL_ONE 1, GL_SRC_COLOR 0x300, GL_ONE_MINUS_SRC_COLOR 0x301,
// GL_SRC_ALPHA 0x302, GL_ONE_MINUS_SRC_ALPHA 0x303, GL_GREATER 0x204, GL_BLEND 0xbe2,
// GL_ALPHA_TEST 0xbc0, GL_MODULATE 0x2100, GL_DECAL 0x2101, GL_REPLACE 0x1e01, GL_COMBINE 0x8570.
struct RetailMaterialRendererState {
    std::uint32_t textureUnits;     // CCommonGLDriver::disableTextures(n) 0x2c6fd9 (0: not called)
    bool basicRenderStates;         // services vt+0x23c setBasicRenderStates
    bool blend;                     // glBlendFunc + glEnable(GL_BLEND)
    bool blendFromMaterial;         // the factors are not constants of the renderer
    std::uint32_t blendSrc, blendDst; // glBlendFunc (default material when blendFromMaterial)
    bool alphaTest;                 // glEnable(GL_ALPHA_TEST) + glAlphaFunc
    std::uint32_t alphaFunc, alphaRefBits;
    std::uint32_t textureEnvMode;   // first direct stage TEXTURE_ENV_MODE (0: none)
    std::uint32_t unsetDisable;     // onUnsetMaterial glDisable cap (0: none)
    std::uint32_t unsetTextureEnvMode; // onUnsetMaterial TEXTURE_ENV_MODE reset (0: none)
};

struct RetailMaterialRendererRecord {
    RetailMaterialRendererClass rendererClass;
    const char *className;
    std::uint32_t vtable;            // the class vtable symbol
    std::uint32_t onSetMaterial;     // vt+0x0 (address point)
    std::uint32_t onUnsetMaterial;   // vt+0x8
    std::uint32_t isTransparentFn;   // vt+0xc
    std::uint32_t vertexAttributeMaskFn; // vt+0x10
    bool transparent;                // isTransparent()
    std::uint32_t vertexAttributeMask; // getVertexAttributeMask()
};
const RetailMaterialRendererRecord &retailMaterialRendererRecord(RetailMaterialRendererClass);

// The renderer object: one IReferenceCounted instance (the lightmap and unsupported objects are
// each registered under several ids). referenceCount models IReferenceCounted+4.
class RetailMaterialRenderer {
  public:
    explicit RetailMaterialRenderer(RetailMaterialRendererClass c) : rendererClass(c) {}
    const RetailMaterialRendererClass rendererClass;
    const RetailMaterialRendererRecord &record() const { return retailMaterialRendererRecord(rendererClass); }
    // onSetMaterial for `materialType`. The lightmap object's state depends on the type (3..9).
    RetailMaterialRendererState state(std::uint32_t materialType) const;
    std::int32_t referenceCount = 1; // operator new + ctor
    void grab() { ++referenceCount; }
    void drop() { --referenceCount; }
};

class RetailMaterialRendererRegistry {
  public:
    struct Entry {
        std::string name; // core::stringc Name
        std::shared_ptr<RetailMaterialRenderer> renderer;
    };
    // CNullDriver::addMaterialRenderer 0x2c28cd: null renderer -1. Otherwise Name = name, or, for a
    // null name while the count is at most 26, sBuiltInMaterialTypeNames[count] (else empty);
    // push_back, grab, return count - 1.
    std::int32_t addMaterialRenderer(const std::shared_ptr<RetailMaterialRenderer> &renderer, const char *name);
    // CNullDriver::addAndDropMaterialRenderer 0x2bf921: vt+0x150(renderer, 0), then drop.
    std::int32_t addAndDropMaterialRenderer(const std::shared_ptr<RetailMaterialRenderer> &renderer);
    std::uint32_t getMaterialRendererCount() const { return static_cast<std::uint32_t>(entries.size()); }
    // 0x2c077d / 0x2c1031: null when id >= count (unsigned compare).
    RetailMaterialRenderer *getMaterialRenderer(std::uint32_t id) const;
    const char *getMaterialRendererName(std::uint32_t id) const;
    // 0x2c1eed: only 26 < id < count.
    void setMaterialRendererName(std::int32_t id, const char *name);
    const std::vector<Entry> &all() const { return entries; }

  private:
    std::vector<Entry> entries;
};

inline constexpr std::uint32_t retailBuiltInMaterialRendererCount = 27;
// sBuiltInMaterialTypeNames 0x47a9c8.
const char *retailBuiltInMaterialTypeName(std::uint32_t id);
// The class COpenGLESDriver::createMaterialRenderers registers at built-in id 0..26.
RetailMaterialRendererClass retailBuiltInMaterialRendererClass(std::uint32_t id);

// COpenGLESDriver::createMaterialRenderers 0x2d00e1: 14 addAndDropMaterialRenderer and 13
// vt+0x150 registrations (lightmap x7 and unsupported x6 share one object, dropped once).
void retailCreateMaterialRenderers(RetailMaterialRendererRegistry &);

// render_handler_irrlicht ctor 0x3cb8d4..0x3cb9b0. `renderer` is the handler's +0x234 slot (set
// null, then every id named "MaterialRenderer_GameSWF" is fetched and grabbed: the last match
// wins). When none matches, a new MaterialRenderer_GameSWF is registered under that name. Returns
// the +0x238 material type.
std::int32_t retailRenderHandlerMaterialRenderer(RetailMaterialRendererRegistry &,
                                                 std::shared_ptr<RetailMaterialRenderer> &renderer);

// Application::Init 0x2d5742..0x2d5798: Application::s_materialRenderer.
std::shared_ptr<RetailMaterialRenderer> retailCreateApplicationMaterialRenderer();

// GS3DStuff::load stage 0 (0x2dfbea..0x2dfbfe): driver->addMaterialRenderer(
// Application::GetMaterialRenderer(), 0). The id is discarded; a second load registers again.
void retailGS3DStuffAddMaterialRenderer(RetailMaterialRendererRegistry &,
                                        const std::shared_ptr<RetailMaterialRenderer> &applicationRenderer);

// The Vulkan path of a renderer selected by `materialType`. The lightmap object has a path only
// for type 3 (OG-027); every class whose path is `none` is listed in MATERIAL_RENDERERS.md.
RetailVulkanMaterialPath retailVulkanMaterialPath(RetailMaterialRendererClass, std::uint32_t materialType);
// The registry lookup a draw makes: the renderer of `materialType` and its Vulkan path. Throws
// for an unregistered id and for a class without a Vulkan path.
RetailVulkanMaterialPath retailSelectVulkanMaterial(const RetailMaterialRendererRegistry &, std::uint32_t materialType);
// For the built-in ids (0..26), the registry every driver holds after createMaterialRenderers.
RetailVulkanMaterialPath retailBuiltInVulkanMaterialPath(std::uint32_t materialType);

// One line per registry id (the oracle's fixture format).
std::string retailMaterialRendererDump(const RetailMaterialRendererRegistry &);

// OG-177: MaterialRenderer_GameSWF::onSetMaterial 0x3cbc95 by int(MaterialTypeParam)
// (__aeabi_f2iz: truncation toward zero). Oracle: port/build/reviews/OG-177/og177_oracle.py.
// Every case runs disableTextures(2), setTexture(0 and 1, TextureLayer[0]) and
// setBasicRenderStates, sets RGB_SCALE 1.0 on the active unit, then glBlendFunc and
// glEnable(GL_BLEND).
//   3  (0x3cbd3e..0x3cbf5a, tail 0x3cc458): factors 0x3cbfb8/0x3cbfbc DST_COLOR, ONE_MINUS_SRC_ALPHA
//   4  (0x3cc230..0x3cc44a, tail 0x3cc452): ONE, literal 0x3cc4ac ONE_MINUS_SRC_COLOR
//   13 (0x3cbfc0..0x3cc1dc, tail 0x3cc44c): literal 0x3cc1d4 (0x3cc22c) DST_COLOR, ONE
// The three cases also set the active unit's TEXTURE_ENV_MODE to MODULATE, select GL_TEXTURE1
// (MultiTextureExtension 0x412e68 is the constant 1) and set it to COMBINE with
// COMBINE_RGB MODULATE(SRC0 PREVIOUS/SRC_ALPHA, SRC1 PREVIOUS/SRC_COLOR) and COMBINE_ALPHA
// REPLACE(SRC0 PREVIOUS/SRC_ALPHA): unit 1 outputs (rgb * a, a) of the unit-0 result. Unit 1 is
// enabled only when the material has a texture (setTexture(1, null) disables GL_TEXTURE_2D).
// Every other value reaches glBlendFunc with uninitialised factors: r0/r1 still hold `this` and
// `lastMaterial` (0x3cbd26). Those are not GL enums, so GL raises GL_INVALID_ENUM and the blend
// factors stay what the previous draw set; no TEXTURE_ENV state other than RGB_SCALE changes.
struct RetailGameSwfMaterialState {
    bool blendFactors;               // false: glBlendFunc(this, lastMaterial), factors unchanged
    std::uint32_t blendSrc, blendDst; // GL enums (when blendFactors)
    bool stage1Combine;              // GL_TEXTURE1 COMBINE: (PREVIOUS.rgb * PREVIOUS.a, PREVIOUS.a)
};
RetailGameSwfMaterialState retailGameSwfMaterialState(std::int32_t materialTypeParam);
// __aeabi_f2iz at 0x3cbcdc.
std::int32_t retailGameSwfMaterialTypeParam(float materialTypeParam);

// render_handler_irrlicht's static SMaterial s_material (0x4bcae4): MaterialType (+0x4) and
// MaterialTypeParam (+0x44), which every GameSWF draw submits.
struct RetailGameSwfMaterial {
    std::uint32_t type = 0;  // zero until the first begin_display
    float typeParam = 0;
};
// TRANSPARENT_TEXTURE_VERTEX_ALPHA: begin_display 0x3cc5dc..0x3cc5f0, end_submit_mask 0x3cd0cc,
// disable_mask 0x3ccff0 (only while an outer mask stays active) and set_blend_mode's other modes.
inline constexpr std::uint32_t retailGameSwfNormalMaterialType = 25;
// render_handler_irrlicht::set_blend_mode(blend_mode::id) 0x3cadd5 (vt+0x30, called only from
// sprite_instance::display 0x3d2f2a with character::get_blend_mode()). `gameSwfType` is the
// handler's +0x238 (the MaterialRenderer_GameSWF id). Nothing changes while MaterialType is 0
// (begin_submit_mask 0x3cc9b0..0x3cc9c0 sets SOLID for the mask pass, and before the first
// begin_display). Modes 3, 4 and 13 (bit mask 0x2018) select `gameSwfType` with
// MaterialTypeParam = float(mode); every other mode selects type 25 and keeps the parameter.
void retailGameSwfSetBlendMode(RetailGameSwfMaterial &material, std::uint32_t mode, std::uint32_t gameSwfType);
