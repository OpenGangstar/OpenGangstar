#pragma once

// OG-132: renderer-independent port of the game's sky box and sun (SKY.md).
//
//   CustomSkyBoxSceneNode (game class, ISceneNode, 2304 bytes)
//     ctor 0x2f96e9(texture, anchor, id), setSkyColor 0x2f84c9, render 0x2f9591,
//     OnRegisterSceneNode 0x2f8495 (visible: registerNodeForRendering(this, 0, 0, pass 2)),
//     getType 0x2f8479 'sky_', getMaterialCount 0x2f8491 = 1.
//   GS3DStuff::load step 7 (0x2dfb15): new CustomSkyBoxSceneNode(getTexture("./backgroundTex.tga"),
//     sunNode, 0) between setOption(16, false/true), root addChild, setRotation(quaternion::set
//     (-pi/2, 0, 0)). Step 4 selects sunNode = city->getSceneNodeFromUID("sun_dummy-node").
//   GS3DStuff::load step 8: the 2048 sun glow (irr::scene::CBillboardSceneNode, add-glow.tga).
//   PlayerTest::switchContext 0x301a75: Context1 sets the sky texture NULL and setSkyColor(true);
//     the other contexts restore the loaded texture and setSkyColor(false), only when the
//     texture changes.
//
// Nothing here draws. Each operation returns the values the original stores on the node or
// passes to the video driver. There is no time-of-day model in the original: the sky colors
// change only through the context switch above.

#include "retail_billboard.h"
#include "retail_scene.h"

#include <array>
#include <cstdint>

inline constexpr std::uint32_t retailSkyBoxNodeType = 0x5f796b73;      // 'sky_'
inline constexpr std::uint32_t retailSkyBoxRenderPass = 2;             // OnRegisterSceneNode
inline constexpr std::uint32_t retailSkyBoxMaterialType = 28;          // SMaterial type in the ctor
inline constexpr std::uint32_t retailSkyBoxVertexCount = 46;           // drawVertexPrimitiveList
inline constexpr std::uint32_t retailSkyBoxPrimitiveCount = 28;        // triangles, 16-bit
inline constexpr float retailSkyBoxRotationX = -1.5707963705062866f;  // GS3DStuff::load step 7
inline constexpr float retailSunDistance = 1000.f;
inline constexpr const char* retailSkyBoxTexturePath = "./backgroundTex.tga";
inline constexpr const char* retailSkyBoxSunTexturePath = "./add-sun.tga";
inline constexpr const char* retailSunGlowTexturePath = "./add-glow.tga";
inline constexpr const char* retailSunNodeUid = "sun_dummy-node";

using RetailSkyVertex = RetailBillboardVertex; // S3DVertex, 36 bytes

// ITexture fields the ctor writes on the sky texture (+0x26, +0x27, each 1, dirtying mask
// 4 and 8 of +0x38 on change). The texture object, not the node, owns them.
struct RetailSkyTextureState {
    std::uint8_t parameter38 = 0, parameter39 = 0;
    std::uint32_t dirty = 0;
};

class RetailSkyBox {
  public:
    // ctor 0x2f96e9. `texture` is an opaque non-zero identity (the original dereferences it),
    // `textureState` the texture's own fields, `sunTexture` the getTexture("./add-sun.tga")
    // result (0 = NULL) and `anchorPosition` the anchor's getPosition().
    RetailSkyBox(std::uint64_t texture, RetailSkyTextureState& textureState, std::uint64_t sunTexture,
                 const RetailBillboardPoint& anchorPosition);

    // setSkyColor 0x2f84c9: four new band colors and the full 44-vertex rewrite, whose band
    // heights differ from the ctor's.
    void setSkyColor(bool enabled);
    // ISceneNode::setMaterialTexture on the node's single material (switchContext).
    void setMaterialTexture(std::uint32_t layer, std::uint64_t texture) { skyMaterial.setTexture(layer, texture); }

    struct RenderInput {
        RetailSceneMatrix absolute = retailSceneIdentity; // the node's absolute transformation
        RetailBillboardPoint cameraPosition{};            // active camera getAbsolutePosition()
        RetailBillboardPoint cameraTarget{};               // active camera getTarget()
        RetailBillboardPoint cameraUp{0, 0, 1};            // active camera getUpVector()
        RetailSceneMatrix cameraAbsolute = retailSceneIdentity; // the camera, the sun's parent
        RetailBillboardPoint anchorPosition{};             // anchor getPosition()
        bool cameraAndDriver = true;                       // scene manager has both
    };
    struct RenderResult {
        bool ran = false;
        // setTransform(ETS_WORLD, world) before and after the sun update, then setMaterial(
        // material()), drawVertexPrimitiveList(vertices, indices, 46, 28, EVT_STANDARD,
        // triangles, 16-bit), then the driver's flush slot.
        RetailSceneMatrix world{};
    };
    // render 0x2f9591. The sun billboard gets setPosition(normalize(anchor) * 1000),
    // updateAbsolutePosition(false) and render(0): its vertices are updated, it is not drawn.
    RenderResult render(const RenderInput&);

    const std::array<RetailSkyVertex, retailSkyBoxVertexCount>& vertices() const { return skyVertices; }
    const std::array<std::uint16_t, 84>& indices() const { return skyIndices; }
    // c0 (top) .. c3 (bottom) at +0x880.
    const std::array<std::uint32_t, 4>& colors() const { return bandColors; }
    const RetailBillboardBox& boundingBox() const { return box; }
    const RetailBillboardMaterial& material() const { return skyMaterial; }

    // The sky-box sun (irr::scene::CBillboardSceneNode, child of the active camera, hidden).
    const RetailIrrBillboard& sun() const { return sunBillboard; }
    const RetailBillboardPoint& sunPosition() const { return sunRelativePosition; }
    const RetailSceneMatrix& sunAbsolute() const { return sunAbsoluteMatrix; }
    bool sunVisible() const { return false; } // setVisible(false) in the ctor; nothing shows it

  private:
    void writeVertices(float middle, float upper);
    std::array<RetailSkyVertex, retailSkyBoxVertexCount> skyVertices{};
    std::array<std::uint16_t, 84> skyIndices{};
    std::array<std::uint32_t, 4> bandColors{};
    RetailBillboardBox box{};
    RetailBillboardMaterial skyMaterial;
    RetailIrrBillboard sunBillboard{{10.f, 10.f}, 0xffffffffu, 0xffffffffu};
    RetailBillboardPoint sunRelativePosition{};
    RetailSceneMatrix sunAbsoluteMatrix = retailSceneIdentity;
};

// normalize(position) * 1000 with vector3d::normalize 0x20a2d1 and float products, as in the
// sky ctor/render and GS3DStuff::load step 8.
RetailBillboardPoint retailSunOffset(const RetailBillboardPoint& anchorPosition);
// The node's relative matrix after setRotation(quaternion::set(-pi/2, 0, 0)), with zero
// position and unit scale; the root is the identity, so this is its absolute matrix.
RetailSceneMatrix retailSkyBoxRelative();
// ISceneNode::updateAbsolutePosition 0x273141 of a camera child at `position`
// (identity rotation, unit scale).
RetailSceneMatrix retailCameraChildAbsolute(const RetailSceneMatrix& cameraAbsolute,
                                            const RetailBillboardPoint& position);

// GS3DStuff::load step 8: addBillboardSceneNode(size 10x10, white), add-glow.tga, type 13,
// flags 2/128/256/512 off, setSize(2048), position normalize(sun)*1000, rendering layer -1,
// visible, active camera child.
struct RetailSunGlow {
    RetailIrrBillboard billboard{{10.f, 10.f}, 0xffffffffu, 0xffffffffu};
    RetailBillboardPoint position{};
    std::int32_t renderingLayer = -1;
    bool visible = true;
};
RetailSunGlow retailCreateSunGlow(std::uint64_t glowTexture, const RetailBillboardPoint& anchorPosition);

// OG-190: PlayerTest::switchContext 0x301a75's sky block (0x301bdc..0x301c2a). `loadedTexture`
// is GS3DStuff::getSkyBoxTexture 0x2dad1d (GS3DStuff::skyBoxTexture), `sky` GS3DStuff::getSkyBox
// 0x2dad09 (the step-7 node; the original dereferences it unconditionally):
//   texture = jail ? NULL : loadedTexture;
//   if (sky->getMaterial(0).TextureLayer[0].Texture != texture) {
//       GS3DStuff::setSkyColor 0x2dbac9(jail) = CustomSkyBoxSceneNode::setSkyColor(jail);
//       sky->setMaterialTexture(0, texture);
//       sky->notifyMaterialChanged();  // vt+0x9c: ISceneNode::notifyMaterialChanged 0x217305,
//   }                                  // `bx lr` on CustomSkyBoxSceneNode (no state)
// Returns whether the texture differed (the block ran).
bool retailSwitchContextSky(RetailSkyBox& sky, std::uint64_t loadedTexture, bool jail);
