#pragma once

// OG-139: renderer-independent port of the billboard scene nodes the retail game
// instantiates. See BILLBOARD.md for the class inventory, the evidence and the
// original-execution comparison.
//
//   CustomBillboardSceneNode (game, derived from irr::collada::CRootSceneNode)
//     ctor 0x2f7b3d/0x2f7bf1, setParent 0x2f79e5, setLength 0x2f7a55, render 0x2f7a21,
//     OnAnimate 0x2f800d, setChildrenMaterialType/Flag 0x2f7c71/0x2f7ca9, setColor 0x2f7ce9
//     getBoundingBox = CEmptySceneNode::getBoundingBox 0x2587c5 (box written by the
//     CEmptySceneNode ctor 0x2587cd), getTransformedBoundingBox = ISceneNode 0x272b05.
//   irr::scene::CBillboardSceneNode (Irrlicht; sun glow and sky-box sun)
//     ctor 0x25250d, setSize 0x252291, getBoundingBox 0x251f41, setColor 0x251f85/0x251fc9,
//     getColor 0x25200d, OnRegisterSceneNode 0x2521f1, render 0x252759.
//   irr::collada::CBillboardSceneNode (createBillboard 0x29d0fd, selected by SNode+76)
//     is not instantiated by any retail resource; it is not ported.
//
// Nothing here draws. Each operation returns the values the original stores or
// passes to the video driver, so a renderer can consume them.

#include "retail_material.h"
#include "retail_scene.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

using RetailBillboardPoint = std::array<float, 3>;
// irr::core::aabbox3d<float>: MinEdge then MaxEdge.
using RetailBillboardBox = std::array<std::array<float, 3>, 2>;

// CEmptySceneNode ctor 0x2587cd box at ISceneNode+0x148, returned by
// CEmptySceneNode::getBoundingBox 0x2587c5. CustomBillboardSceneNode and
// irr::collada::CSceneNode both inherit this getter unchanged.
inline constexpr RetailBillboardBox retailEmptySceneNodeBox{{{-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f}}};

// ISceneNode::getTransformedBoundingBox 0x272b05 when flag 0x200 is set (the
// absolute transform changed): getBoundingBox() transformed by transformBoxEx
// 0x243cad with the cached absolute matrix. The original then caches the result
// until the next absolute update; callers own that cache.
RetailBillboardBox retailBillboardTransformedBox(const RetailSceneMatrix& absolute,
                                                 const RetailBillboardBox& local = retailEmptySceneNodeBox);

// Per-node SMaterial state: the shared scalar state plus the material type and
// the four texture layers (opaque texture identities; 0 = NULL).
struct RetailBillboardMaterial {
    RetailMaterialState state;
    std::uint32_t type = 0;                 // SMaterial+4
    std::array<std::uint64_t, 4> textures{}; // SMaterial layers[i].texture
    // ISceneNode::setMaterialType 0x2729b9 per material: changed type dirties mask1.
    void setType(std::uint32_t value);
    // ISceneNode::setMaterialTexture 0x272929 per material (layer <= 3 only):
    // a different texture dirties mask2.
    void setTexture(std::uint32_t layer, std::uint64_t texture);
};

// ---------------------------------------------------------------------------
// CustomBillboardSceneNode. Built by CGameFactory::createNode 0x2dbf59 for an
// SNode whose `billboard` user property parses as 1 (the 801 city library roots),
// by CGameBillboardFactory::createScene 0x2fc25d as the scene root (Lock's
// sfx_lock.bdae and Item's badge/collectible glow pools), and by CCarFactory
// createNode 0x30a6a1 (no retail vehicle carries the property).
//
// The node's TRS comes from constructNode 0x29692d (setPosition/Rotation/Scale
// from the SNode after createNode); this object holds only the billboard state.
class RetailCustomBillboard {
  public:
    // Ctor: animation fields zero, then setParent(NULL) hides the node.
    RetailCustomBillboard() = default;

    bool visible() const { return visibleFlag; }
    // ISceneNode::setVisible as used by BuildRootNodes/updateVisibility.
    void setVisible(bool value) { visibleFlag = value; }

    // setParent 0x2f79e5: a non-NULL parent different from the current one is
    // stored, arms the animation and shows the node; the same parent changes
    // nothing; NULL clears the parent and hides the node. `parent` is an opaque
    // non-zero node identity (0 = NULL).
    void setParent(std::uint64_t parent);
    std::uint64_t parent() const { return billboardParent; }
    void activateAnimation() { animationActive = true; }
    void setParentOffsetZ(int offset) { parentOffsetZ = offset; }

    // setLength 0x2f7a55. When the first animator has a timeline controller the
    // original calls controller->setLoop(animationLoops) and takes its current
    // clip length; `clipLength` carries that value (the caller performs setLoop
    // with loops()). Otherwise the supplied length is stored.
    void setLength(std::uint32_t length, std::optional<std::uint32_t> clipLength = std::nullopt);
    bool loops() const { return animationLoops; }

    // render 0x2f7a21 is empty: the billboard itself draws nothing.
    // getBoundingBox: CEmptySceneNode's box.
    static constexpr const RetailBillboardBox& boundingBox() { return retailEmptySceneNodeBox; }

    struct AnimateInput {
        std::uint32_t time = 0;
        RetailBillboardPoint cameraPosition{};   // CameraManager camera getAbsolutePosition()
        RetailBillboardPoint cameraTarget{};     // camera getTarget()
        RetailBillboardPoint parentPosition{};   // parent getPosition(), read only with a parent
    };
    struct AnimateResult {
        bool ran = false;                             // isVisible() was true
        RetailSceneQuaternion rotation{0, 0, 0, 1};   // value passed to setRotation
        std::optional<RetailBillboardPoint> position; // value passed to setPosition (parent only)
        // Time argument of the CRootSceneNode::OnAnimate 0x29c541 call the host
        // must perform on the node (animators, absolute update, children).
        std::uint32_t rootAnimateTime = 0;
    };
    // OnAnimate 0x2f800d. Invisible: only the last time is stored. Visible: the
    // camera-facing rotation (forward = horizontal camera direction, up = +Z)
    // is set, then the parent follow and animation clock run.
    AnimateResult onAnimate(const AnimateInput&);

    // Raw state, for comparison with the original object (+0x1f8..+0x20c).
    bool active() const { return animationActive; }
    std::uint32_t time() const { return animationTime; }
    std::uint32_t length() const { return animationLength; }
    std::uint32_t lastTime() const { return previousTime; }
    int offsetZ() const { return parentOffsetZ; }

  private:
    std::uint64_t billboardParent = 0;
    bool visibleFlag = false;
    bool animationActive = false, animationLoops = false;
    std::uint32_t animationTime = 0, animationLength = 0, previousTime = 0;
    int parentOffsetZ = 0;
};

// Camera-facing rotation of OnAnimate: normalized horizontal forward, right =
// forward x (0,0,1), up = right x forward, rows (right, forward, up) of a
// matrix converted by quaternion::operator=(matrix4) 0x1c8db1.
RetailSceneQuaternion retailCustomBillboardRotation(const RetailBillboardPoint& cameraPosition,
                                                    const RetailBillboardPoint& cameraTarget);

// Material helpers over a host scene subtree (Lock::Lock uses them on the
// sfx_lock.bdae root). Node tags are ISceneNode::getType values.
struct RetailBillboardMaterialNode {
    std::uint32_t type = 0;
    std::vector<RetailBillboardMaterial> materials;        // getMaterialCount/getMaterial
    std::vector<RetailBillboardMaterialNode*> children;    // child list order
};
// setChildrenMaterialType 0x2f7c71 / setChildrenMaterialFlag 0x2f7ca9: the node
// itself, then every child recursively, every material.
void retailCustomBillboardSetChildrenMaterialType(RetailBillboardMaterialNode&, std::uint32_t type);
void retailCustomBillboardSetChildrenMaterialFlag(RetailBillboardMaterialNode&, std::uint32_t flag, bool value);
// setColor 0x2f7ce9: an ordinary ('daem') or skinned ('daes') mesh node sets its
// material0 current color (RetailMaterialState::setColor selector 0) and stops;
// any other node recurses into its children.
void retailCustomBillboardSetColor(RetailBillboardMaterialNode&, std::uint32_t color);

// ---------------------------------------------------------------------------
// irr::scene::CBillboardSceneNode (created by addBillboardSceneNode 0x21895d).
struct RetailBillboardVertex {   // S3DVertex, 36 bytes
    RetailBillboardPoint position{};
    RetailBillboardPoint normal{};
    std::uint32_t color = 0;     // SColor word
    std::array<float, 2> texture{};
};

class RetailIrrBillboard {
  public:
    // ctor 0x25250d(id, position, size, colorTop, colorBottom): default
    // SMaterial, zeroed vertices, texture coordinates (1,1) (1,0) (0,0) (0,1),
    // colors bottom/top/top/bottom, indices 0,1,2,0,2,3, then setSize.
    RetailIrrBillboard(const std::array<float, 2>& size, std::uint32_t colorTop, std::uint32_t colorBottom);

    // setSize 0x252291: zero width/height become 1, the box is the cube of
    // half-extent (width + height) / 6 from the SUPPLIED values.
    void setSize(const std::array<float, 2>& size);
    const std::array<float, 2>& size() const { return billboardSize; }
    const RetailBillboardBox& boundingBox() const { return box; }
    void setColor(std::uint32_t overall);
    void setColor(std::uint32_t top, std::uint32_t bottom);
    std::pair<std::uint32_t, std::uint32_t> color() const; // top, bottom

    RetailBillboardMaterial& material() { return billboardMaterial; } // getMaterialCount() == 1
    const RetailBillboardMaterial& material() const { return billboardMaterial; }
    const std::array<RetailBillboardVertex, 4>& vertices() const { return billboardVertices; }
    const std::array<std::uint16_t, 6>& indices() const { return billboardIndices; }

    // OnRegisterSceneNode 0x2521f1: when visible, registerNodeForRendering(node,
    // material, 1, pass 3) before the base registration of the children.
    static constexpr std::uint32_t renderPass = 3;

    struct RenderInput {
        RetailBillboardPoint position{};          // node getAbsolutePosition()
        RetailSceneQuaternion rotation{0, 0, 0, 1}; // node relative rotation (ISceneNode+0xb8)
        RetailBillboardPoint cameraPosition{};
        RetailBillboardPoint cameraTarget{};
        RetailBillboardPoint cameraUp{0, 0, 1};
        bool draw = true;                         // render(void*) argument != NULL
    };
    struct RenderResult {
        bool ran = false;   // false when the scene manager had no camera or driver
        bool drawn = false; // setTransform(world, identity), setMaterial, drawVertexPrimitiveList
                            // (vertices, indices, 0, 4 vertices, 2 primitives, EVT_STANDARD,
                            //  triangles, 16-bit indices)
    };
    // render 0x252759: the original Irrlicht camera-facing quad, then every
    // corner rotated about the position by the node's relative rotation
    // (quaternion * vector 0x251d99). Vertices are stored on the node.
    RenderResult render(const RenderInput&, bool cameraAndDriver = true);

  private:
    std::array<float, 2> billboardSize{};
    RetailBillboardBox box{};
    RetailBillboardMaterial billboardMaterial;
    std::array<RetailBillboardVertex, 4> billboardVertices{};
    std::array<std::uint16_t, 6> billboardIndices{0, 1, 2, 0, 2, 3};
};
